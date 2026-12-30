/*
  ArduinoBLE on WCH's BLE stack: ATTClass

  ArduinoBLE's ATTClass is an ATT server for the attributes of GATTClass and an
  ATT client, on L2CAP packets of HCI. WCH's stack has its own ATT and GATT
  (TI's GATTServApp and GATT client): this ATTClass connects ArduinoBLE's GATT
  database and remote attributes with them.

  Server: GATTClass's attribute list (the service, each characteristic twice -
  declaration and value - and its descriptors) is one table of the stack's per
  service, registered with GATTServApp_RegisterService() when the services are
  added (HCI.poll(), before advertising). The handles the stack assigns go back
  to the characteristics. Reads and writes of values and descriptors come to the
  table's callbacks, which call BLELocalCharacteristic's readValue()/writeValue()
  /writeCccdValue() like ArduinoBLE's ATT server, with the same events. The
  Client Characteristic Configuration descriptors (0x2902) are the stack's, per
  connection; the characteristic's value is the one ArduinoBLE keeps.

  Client: the stack's GATT client procedures for discoverAttributes(), readReq(),
  writeReq() and writeCmd(), with ArduinoBLE's response format; pairing when the
  peripheral answers with a security error.

  The stack's callbacks reach ATTClass's members through handleData() (with no
  data), so that ArduinoBLE's classes stay unchanged: their protected members
  are open to ATTClass.
*/

#include "utility/wch/BLEChipWch.h"

#if defined(ARDUINOBLE_WCH)

#include "utility/wch/BLEStackWch.h"

#include "utility/ATT.h"
#include "utility/BLELinkedList.h"
#include "utility/BLEUuid.h"
#include "utility/GATT.h"
#include "utility/HCI.h"

#include "local/BLELocalAttribute.h"
#include "local/BLELocalCharacteristic.h"
#include "local/BLELocalDescriptor.h"
#include "local/BLELocalService.h"

#include "remote/BLERemoteDevice.h"
#include "remote/BLERemoteService.h"

#include "BLEProperty.h"

// ArduinoBLE's ATT opcodes in the client's responses
#define ATT_OP_ERROR           0x01
#define ATT_OP_READ_REQ        0x0a
#define ATT_OP_READ_RESP       0x0b
#define ATT_OP_WRITE_REQ       0x12
#define ATT_OP_WRITE_RESP      0x13

// "Client Characteristic Configuration Descriptor Improperly Configured"
#define ATT_ERR_CCCD_IMPROPERLY_CONFIGURED 0xFD

#define PAIRING_TIMEOUT 30000  // SMP's own timeout; passkey entry takes time

// exported by WCH's stack (libwchble V1.4, LIBCH58xBLE V2.1), but not in its header
extern "C" uint8_t GAPBondMgr_LinkEst(uint8_t addrType, uint8_t *pDevAddr, uint16_t connHandle, uint8_t role);
extern "C" uint8_t GAPBondMgr_ResolveAddr(uint8_t addrType, uint8_t *pDevAddr, uint8_t *pResolvedAddr);
extern "C" bStatus_t tmos_snv_write(tmosSnvId_t id, tmosSnvLen_t len, void *pBuf);

/* the stack's tables of GATTClass's services */

// what an entry of a table is
enum {
  KIND_SERVICE = 0,
  KIND_CHAR_DECL,
  KIND_CHAR_VALUE,
  KIND_CCCD,
  KIND_DESCRIPTOR,
};

struct BLEWchService {
  gattAttribute_t *table;
  uint16_t count;
  BLELocalAttribute **owners;  // the attribute of each entry
  uint8_t *kinds;
  uint8_t *properties;         // the declarations' values
  gattAttrType_t serviceType;  // the service declaration's value
};

static BLELinkedList<BLEWchService *> bleServices;
static unsigned int bleSyncedAttributes = 0;  // GATTClass's attributes that have a table
static bool bleSyncOk = true;

static bool bleFindEntry(gattAttribute_t *pAttr, BLEWchService **pService, uint16_t *pIndex) {
  for (unsigned int s = 0; s < bleServices.size(); s++) {
    BLEWchService *service = bleServices.get(s);
    if (pAttr >= service->table && pAttr < service->table + service->count) {
      *pService = service;
      *pIndex = pAttr - service->table;
      return true;
    }
  }
  return false;
}

// the stack's CCC table of a characteristic, by its value handle
static gattCharCfg_t *bleCccTable(uint16_t valueHandle) {
  for (unsigned int s = 0; s < bleServices.size(); s++) {
    BLEWchService *service = bleServices.get(s);
    for (uint16_t i = 0; i < service->count; i++) {
      if (service->kinds[i] != KIND_CHAR_VALUE || service->table[i].handle != valueHandle) {
        continue;
      }
      for (uint16_t j = i + 1; j < service->count && service->kinds[j] != KIND_CHAR_DECL; j++) {
        if (service->kinds[j] == KIND_CCCD) {
          return (gattCharCfg_t *)service->table[j].pValue;
        }
      }
      return NULL;
    }
  }
  return NULL;
}

static void bleFreeService(BLEWchService *service) {
  if (service == NULL) {
    return;
  }
  if (service->table != NULL) {
    for (uint16_t i = 0; i < service->count; i++) {
      if (service->kinds != NULL && service->kinds[i] == KIND_CCCD) {
        free(service->table[i].pValue);
      }
    }
  }
  free(service->table);
  free(service->owners);
  free(service->kinds);
  free(service->properties);
  delete service;
}

void bleAttClear(void) {
  for (unsigned int s = 0; s < bleServices.size(); s++) {
    BLEWchService *service = bleServices.get(s);
    gattAttribute_t *attrs;
    GATTServApp_DeregisterService(service->table[0].handle, &attrs);
    bleFreeService(service);
  }
  bleServices.clear();
  bleSyncedAttributes = 0;
  bleSyncOk = true;
}

void bleAttConnectionUp(uint16_t connHandle) {
  (void)connHandle;
}

void bleAttConnectionDown(uint16_t connHandle) {
  // the stack's subscriptions of the connection end with it
  for (unsigned int s = 0; s < bleServices.size(); s++) {
    BLEWchService *service = bleServices.get(s);
    for (uint16_t i = 0; i < service->count; i++) {
      if (service->kinds[i] == KIND_CCCD) {
        GATTServApp_InitCharCfg(connHandle, (gattCharCfg_t *)service->table[i].pValue);
      }
    }
  }
}

/* the way in: the stack's callbacks hand their event to ATT.handleData() */

enum {
  EVENT_NONE,
  EVENT_SYNC,
  EVENT_PENDING,
  EVENT_READ,
  EVENT_WRITE,
  EVENT_GATT_MESSAGE,
  EVENT_PAIR_STATE,
};

struct BLEAttEvent {
  uint8_t kind;
  uint8_t status;  // the result
  BLEWchService *service;
  uint16_t index;
  gattAttribute_t *attr;
  uint8_t *value;
  uint16_t *length;
  uint16_t len;
  uint16_t offset;
  uint16_t maxLen;
  gattMsgEvent_t *msg;
  uint8_t state;
};

static BLEAttEvent bleAttEvent;

static uint8_t bleAttCall(BLEAttEvent &event, uint16_t connHandle) {
  BLEAttEvent saved = bleAttEvent;  // a handler may cause another event
  bleAttEvent = event;
  ATT.handleData(connHandle, 0, NULL);
  uint8_t status = bleAttEvent.status;
  bleAttEvent = saved;
  return status;
}

bool bleAttPending(void) {
  BLEAttEvent event = {};  // GATTClass's attribute list is ATTClass's to read
  event.kind = EVENT_PENDING;
  return bleAttCall(event, BLE_WCH_NO_CONNECTION) != 0;
}

bool bleAttSync(void) {
  if (bleAttPending() && !bleStackBusy()) {  // else in the next HCI.poll() or delay()
    BLEAttEvent event = {};
    event.kind = EVENT_SYNC;
    bleAttCall(event, BLE_WCH_NO_CONNECTION);
  }
  return bleSyncOk;
}

static uint8_t bleReadAttr(uint16_t connHandle, gattAttribute_t *pAttr, uint8_t *pValue, uint16_t *pLen,
                           uint16_t offset, uint16_t maxLen, uint8_t method) {
  (void)method;
  BLEAttEvent event = {};
  if (!bleFindEntry(pAttr, &event.service, &event.index)) {
    return ATT_ERR_ATTR_NOT_FOUND;
  }
  event.kind = EVENT_READ;
  event.attr = pAttr;
  event.value = pValue;
  event.length = pLen;
  event.offset = offset;
  event.maxLen = maxLen;
  return bleAttCall(event, connHandle);
}

static uint8_t bleWriteAttr(uint16_t connHandle, gattAttribute_t *pAttr, uint8_t *pValue, uint16_t len,
                            uint16_t offset, uint8_t method) {
  (void)method;
  BLEAttEvent event = {};
  if (!bleFindEntry(pAttr, &event.service, &event.index)) {
    return ATT_ERR_ATTR_NOT_FOUND;
  }
  event.kind = EVENT_WRITE;
  event.attr = pAttr;
  event.value = pValue;
  event.len = len;
  event.offset = offset;
  return bleAttCall(event, connHandle);
}

static gattServiceCBs_t bleServiceCallbacks = {
  bleReadAttr,
  bleWriteAttr,
  NULL,  // authorization
};

void bleAttGattMessage(gattMsgEvent_t *msg) {
  BLEAttEvent event = {};
  event.kind = EVENT_GATT_MESSAGE;
  event.msg = msg;
  bleAttCall(event, msg->connHandle);
}

void bleAttPairState(uint16_t connHandle, uint8_t state, uint8_t status) {
  BLEAttEvent event = {};
  event.kind = EVENT_PAIR_STATE;
  event.state = state;
  event.status = status;
  bleAttCall(event, connHandle);
}

/* the GATT client's procedures (one at a time) */

enum {
  PROC_NONE,
  PROC_MTU,
  PROC_SERVICES,
  PROC_CHARACTERISTICS,
  PROC_DESCRIPTORS,
  PROC_READ,
  PROC_WRITE,
};

static struct {
  uint8_t kind;
  bool done;
  bool ok;
  bool sent;  // the request went out: an earlier, timed-out request's answer isn't ours
  uint8_t attError;
  uint16_t connHandle;
  BLERemoteDevice *device;                  // PROC_SERVICES
  BLEUuid *serviceUuid;                     // PROC_SERVICES: the filter, or NULL
  BLERemoteService *service;                // PROC_CHARACTERISTICS
  BLERemoteCharacteristic *characteristic;  // PROC_DESCRIPTORS
  uint8_t *buffer;                          // PROC_READ: the value
  int bufferSize;
  int valueLength;
} bleProc;

static bool blePairingDone = true;
static bool blePairingNew = false;  // a new pairing, not the encryption with a bond

// false while another procedure waits: a handler that HCI.poll() calls then can't
// use the client
static bool bleProcStart(uint8_t kind, uint16_t connHandle) {
  if (bleProc.kind != PROC_NONE) {
    return false;
  }
  memset(&bleProc, 0, sizeof(bleProc));
  bleProc.kind = kind;
  bleProc.connHandle = connHandle;
  return true;
}

static void bleProcFinish(bool ok) {
  bleProc.done = true;
  bleProc.ok = ok;
}

// the connection ends, and its BLERemoteDevice: also an answer that already came
// is of no use
static void bleProcConnectionDown(uint16_t connHandle) {
  if (bleProc.kind != PROC_NONE && bleProc.connHandle == connHandle) {
    bleProcFinish(false);
  }
}

static bool bleUp(uint16_t connHandle) {
  return connHandle != BLE_WCH_NO_CONNECTION && linkDB_Up(connHandle);
}

// waits for the end of the procedure; false on failure or timeout
static bool bleProcWait(unsigned long timeout) {
  uint32_t start = millis();
  while (!bleProc.done && bleUp(bleProc.connHandle) && millis() - start < timeout) {
    HCI.poll();
  }
  bool ok = bleProc.done && bleProc.ok;
  bleProc.kind = PROC_NONE;  // late answers are ignored
  return ok;
}

// sends a request, retrying while the stack has no buffer or another request is pending
template <typename F> static bStatus_t bleProcSend(unsigned long timeout, F send) {
  uint32_t start = millis();
  bStatus_t status;
  while ((status = send()) == MSG_BUFFER_NOT_AVAIL || status == blePending || status == bleNoResources) {
    if (!bleUp(bleProc.connHandle) || millis() - start > timeout) {
      break;
    }
    HCI.poll();
    if (bleProc.done) {  // disconnected
      status = bleNotConnected;
      break;
    }
  }
  if (status != SUCCESS) {
    bleProc.kind = PROC_NONE;
  } else {
    bleProc.sent = true;
  }
  return status;
}

static bool bleSecurityError(uint8_t attError) {
  return attError == ATT_ERR_INSUFFICIENT_AUTHEN || attError == ATT_ERR_INSUFFICIENT_ENCRYPT ||
         attError == ATT_ERR_INSUFFICIENT_KEY_SIZE;
}

static bool bleKeySizeValid(const gapBondLTK_t &ltk) {
  return ltk.keySize >= 7 && ltk.keySize <= 16;
}

// After LE Secure Connections pairing, WCH's bond manager (V1.4) stores the LTK
// only as the local LTK, which the peripheral role encrypts with. The central
// role encrypts with the device LTK, which legacy pairing gets from the
// peripheral: without it a central never re-encrypts with the bond. The LTK of
// LE Secure Connections is the same on both sides (EDIV and Rand 0): copy it.
static void bleCompleteScBond(uint16_t connHandle) {
  linkDBItem_t *link = linkDB_Find(connHandle);
  if (link == NULL) {
    return;
  }
  uint8_t index = GAPBondMgr_ResolveAddr(link->addrType, link->addr, NULL);
  gapBondLTK_t local, device;
  if (tmos_snv_read(localLTKNvID(index), sizeof(local), &local) != SUCCESS || !bleKeySizeValid(local) ||
      local.div != 0) {
    return;
  }
  for (unsigned int i = 0; i < sizeof(local.rand); i++) {
    if (local.rand[i] != 0) {
      return;
    }
  }
  // a device LTK that is already there may be the one of an earlier bond
  if (tmos_snv_read(devLTKNvID(index), sizeof(device), &device) == SUCCESS &&
      memcmp(&device, &local, sizeof(local)) == 0) {
    return;
  }
  tmos_snv_write(devLTKNvID(index), sizeof(local), &local);
  GAPBondMgr_SetParameter(GAPBOND_BOND_UPDATE, 0, NULL);  // to flash
}

// encrypts a connection of the central role: with the keys of a bond, else by
// pairing. True if it became encrypted. An encrypted connection that still isn't
// enough (no MITM) isn't paired again.
static bool bleSecure(uint16_t connHandle) {
  linkDBItem_t *link = linkDB_Find(connHandle);
  if (link == NULL || linkDB_State(connHandle, LINK_ENCRYPTED) || bleStackBusy()) {
    return false;
  }
  // a bond made in the peripheral role has no device LTK: the stack would do nothing
  bleCompleteScBond(connHandle);
  // also when not pairable: with a bond this encrypts the link, a new
  // pairing is refused in the pair state callback
  blePairingDone = false;
  blePairingNew = false;
  uint8_t mode = GAPBOND_PAIRING_MODE_INITIATE;
  GAPBondMgr_SetParameter(GAPBOND_CENT_PAIRING_MODE, sizeof(mode), &mode);
  GAPBondMgr_LinkEst(link->addrType, link->addr, connHandle, GAP_PROFILE_CENTRAL);
  bleStackApplyBondParameters();
  uint32_t start = millis();
  while (!blePairingDone && bleUp(connHandle) && millis() - start < PAIRING_TIMEOUT) {
    HCI.poll();
    yield();  // USB: this can take seconds
  }
  return bleUp(connHandle) && linkDB_State(connHandle, LINK_ENCRYPTED);
}

static BLEDevice bleNoDevice;

/* ATTClass */

ATTClass::ATTClass() :
  _maxMtu(23),
  _timeout(5000),
  _longWriteHandle(0x0000),
  _longWriteValue(NULL),
  _longWriteValueLength(0)
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    _peers[i].connectionHandle = 0xffff;
    _peers[i].role = 0x00;
    _peers[i].addressType = 0x00;
    memset(_peers[i].address, 0x00, sizeof(_peers[i].address));
    memset(_peers[i].resolvedAddress, 0x00, sizeof(_peers[i].resolvedAddress));
    _peers[i].mtu = 23;
    _peers[i].device = NULL;
    _peers[i].encryption = 0x0;
  }

  memset(_eventHandlers, 0x00, sizeof(_eventHandlers));
}

ATTClass::~ATTClass()
{
  if (_longWriteValue) {
    free(_longWriteValue);
  }
}

void ATTClass::setMaxMtu(uint16_t maxMtu)
{
  _maxMtu = maxMtu;
}

void ATTClass::setTimeout(unsigned long timeout)
{
  _timeout = timeout;
}

bool ATTClass::connect(uint8_t peerBdaddrType, uint8_t peerBdaddr[6])
{
  if (HCI.leCreateConn(0x0060, 0x0030, 0x00, peerBdaddrType, peerBdaddr, 0x00,
                        0x0006, 0x000c, 0x0000, 0x00c8, 0x0004, 0x0006) != 0) {
    return false;
  }

  bool isConnected = false;

  for (unsigned long start = millis(); (millis() - start) < _timeout;) {
    HCI.poll();

    isConnected = connected(peerBdaddrType, peerBdaddr);

    if (isConnected) {
      break;
    }
  }

  if (!isConnected) {
    HCI.leCancelConn();
  }

  return isConnected;
}

bool ATTClass::disconnect(uint8_t peerBdaddrType, uint8_t peerBdaddr[6])
{
  uint16_t connHandle = connectionHandle(peerBdaddrType, peerBdaddr);
  if (connHandle == 0xffff) {
    return false;
  }

  HCI.disconnect(connHandle);

  for (unsigned long start = millis(); (millis() - start) < _timeout;) {
    HCI.poll();

    if (!connected(connHandle)) {
      return true;
    }
  }

  return false;
}

bool ATTClass::discoverAttributes(uint8_t peerBdaddrType, uint8_t peerBdaddr[6], const char* serviceUuidFilter)
{
  uint16_t connHandle = connectionHandle(peerBdaddrType, peerBdaddr);
  if (connHandle == 0xffff || bleStackBusy()) {
    return false;
  }

  // send MTU request
  if (!exchangeMtu(connHandle)) {
    return false;
  }

  // find the device entry for the peer
  BLERemoteDevice* device = NULL;

  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle == connHandle) {
      if (_peers[i].device == NULL) {
        _peers[i].device = new BLERemoteDevice();
      }

      device = _peers[i].device;

      break;
    }
  }

  if (device == NULL) {
    return false;
  }

  if (serviceUuidFilter == NULL) {
    // clear existing services
    device->clearServices();
  } else {
    int serviceCount = device->serviceCount();

    for (int i = 0; i < serviceCount; i++) {
      BLERemoteService* service = device->service(i);

      if (strcasecmp(service->uuid(), serviceUuidFilter) == 0) {
        // found an existing service with same UUID
        return true;
      }
    }
  }

  // discover services
  if (!discoverServices(connHandle, device, serviceUuidFilter)) {
    return false;
  }

  // discover characteristics
  if (!discoverCharacteristics(connHandle, device)) {
    return false;
  }

  // discover descriptors
  if (!discoverDescriptors(connHandle, device)) {
    return false;
  }

  return true;
}

void ATTClass::addConnection(uint16_t handle, uint8_t role, uint8_t peerBdaddrType,
                              uint8_t peerBdaddr[6], uint16_t /*interval*/,
                              uint16_t /*latency*/, uint16_t /*supervisionTimeout*/,
                              uint8_t /*masterClockAccuracy*/)
{
  int peerIndex = -1;

  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle == 0xffff) {
      peerIndex = i;
      break;
    }
  }

  if (peerIndex == -1) {
    // bail, no space
    return;
  }

  _peers[peerIndex].connectionHandle = handle;
  _peers[peerIndex].role = role;
  _peers[peerIndex].mtu = 23;
  _peers[peerIndex].addressType = peerBdaddrType;
  memcpy(_peers[peerIndex].address, peerBdaddr, sizeof(_peers[peerIndex].address));
  // the stack resolves private addresses of bonded devices itself
  memset(_peers[peerIndex].resolvedAddress, 0, sizeof(_peers[peerIndex].resolvedAddress));
  _peers[peerIndex].encryption = PEER_ENCRYPTION::NO_ENCRYPTION;
  // the MTU may have been exchanged before ATTClass learnt about the connection
  linkDBItem_t *link = linkDB_Find(handle);
  if (link != NULL && link->MTU > _peers[peerIndex].mtu) {
    _peers[peerIndex].mtu = link->MTU;
  }

  if (_eventHandlers[BLEConnected]) {
    _eventHandlers[BLEConnected](BLEDevice(peerBdaddrType, peerBdaddr));
  }
}

void ATTClass::handleData(uint16_t connectionHandle, uint8_t /*dlen*/, uint8_t data[])
{
  if (data != NULL) {
    return;  // no L2CAP packets: the stack has the ATT protocol
  }

  BLEAttEvent& event = bleAttEvent;

  // the device of a connection, like ArduinoBLE's events have it
  BLEDevice device = bleNoDevice;
  int peerIndex = -1;
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle == connectionHandle && connectionHandle != 0xffff) {
      peerIndex = i;
      device = BLEDevice(_peers[i].addressType, _peers[i].address);
      break;
    }
  }
  if (peerIndex < 0 && connectionHandle != BLE_WCH_NO_CONNECTION) {
    // a request before HCI.poll() reported the connection
    linkDBItem_t *link = linkDB_Find(connectionHandle);
    if (link != NULL) {
      device = BLEDevice(link->addrType, link->addr);
    }
  }

  switch (event.kind) {
    case EVENT_PENDING:
      bleAttEvent.status = bleSyncedAttributes < GATT.attributeCount();
      break;
    case EVENT_SYNC: {
      // registers GATTClass's new services with the stack
      unsigned int count = GATT.attributeCount();
      while (bleSyncedAttributes < count) {
        unsigned int first = bleSyncedAttributes;
        BLELocalAttribute* attribute = GATT.attribute(first);
        unsigned int last = first + 1;
        while (last < count && GATT.attribute(last)->type() != BLETypeService) {
          last++;
        }
        bleSyncedAttributes = last;
        if (attribute->type() != BLETypeService) {
          continue;
        }
        BLELocalService* service = (BLELocalService*)attribute;
        uint16_t n = last - first;

        BLEWchService* wch = new BLEWchService();
        if (wch == NULL) {
          bleSyncOk = false;
          continue;
        }
        memset(wch, 0, sizeof(*wch));
        wch->count = n;
        wch->table = (gattAttribute_t*)calloc(n, sizeof(gattAttribute_t));
        wch->owners = (BLELocalAttribute**)calloc(n, sizeof(BLELocalAttribute*));
        wch->kinds = (uint8_t*)calloc(n, 1);
        wch->properties = (uint8_t*)calloc(n, 1);
        bool ok = wch->table != NULL && wch->owners != NULL && wch->kinds != NULL && wch->properties != NULL;

        wch->serviceType.len = service->uuidLength();
        wch->serviceType.uuid = service->uuidData();

        uint8_t writeSecurity = 0;  // of the last characteristic, for its descriptors
        BLELocalCharacteristic* lastCharacteristic = NULL;
        for (uint16_t i = 0; ok && i < n; i++) {
          BLELocalAttribute* a = GATT.attribute(first + i);
          gattAttribute_t* entry = &wch->table[i];
          wch->owners[i] = a;

          if (i == 0) {
            entry->type.len = ATT_BT_UUID_SIZE;
            entry->type.uuid = primaryServiceUUID;
            entry->permissions = GATT_PERMIT_READ;
            entry->pValue = (uint8_t*)&wch->serviceType;
            wch->kinds[i] = KIND_SERVICE;
          } else if (a->type() == BLETypeCharacteristic && a != lastCharacteristic) {
            // the declaration: the stack builds its value from the properties and the next entry
            BLELocalCharacteristic* c = (BLELocalCharacteristic*)a;
            lastCharacteristic = c;
            wch->properties[i] = c->properties();
            entry->type.len = ATT_BT_UUID_SIZE;
            entry->type.uuid = characterUUID;
            entry->permissions = GATT_PERMIT_READ;
            entry->pValue = &wch->properties[i];
            wch->kinds[i] = KIND_CHAR_DECL;
          } else if (a->type() == BLETypeCharacteristic) {
            // the value
            BLELocalCharacteristic* c = (BLELocalCharacteristic*)a;
            uint8_t security = 0;  // what reading and writing need
            if (c->permissions() & (BLEAuthentication >> 8)) {
              security = GATT_PERMIT_AUTHEN_READ | GATT_PERMIT_AUTHEN_WRITE;
            } else if (c->permissions() & (BLEEncryption >> 8)) {
              security = GATT_PERMIT_ENCRYPT_READ | GATT_PERMIT_ENCRYPT_WRITE;
            }
            uint8_t readSecurity = security & (GATT_PERMIT_AUTHEN_READ | GATT_PERMIT_ENCRYPT_READ);
            writeSecurity = security & (GATT_PERMIT_AUTHEN_WRITE | GATT_PERMIT_ENCRYPT_WRITE);
            entry->type.len = c->uuidLength();
            entry->type.uuid = c->uuidData();
            entry->permissions =
              ((c->properties() & BLERead) ? GATT_PERMIT_READ | readSecurity : 0) |
              ((c->properties() & (BLEWrite | BLEWriteWithoutResponse)) ? GATT_PERMIT_WRITE | writeSecurity : 0);
            entry->pValue = (uint8_t*)c->value();  // not used: the callbacks have the value
            wch->kinds[i] = KIND_CHAR_VALUE;
          } else if (a->type() == BLETypeDescriptor && a->uuidLength() == 2 &&
                     a->uuidData()[0] == 0x02 && a->uuidData()[1] == 0x29) {
            // 0x2902: the stack's per connection
            gattCharCfg_t* ccc = (gattCharCfg_t*)calloc(GATT_MAX_NUM_CONN, sizeof(gattCharCfg_t));
            if (ccc == NULL) {
              ok = false;
              break;
            }
            GATTServApp_InitCharCfg(INVALID_CONNHANDLE, ccc);
            entry->type.len = ATT_BT_UUID_SIZE;
            entry->type.uuid = clientCharCfgUUID;
            // subscribing needs the same security as writing
            entry->permissions = GATT_PERMIT_READ | GATT_PERMIT_WRITE | writeSecurity;
            entry->pValue = (uint8_t*)ccc;
            wch->kinds[i] = KIND_CCCD;
          } else {
            BLELocalDescriptor* d = (BLELocalDescriptor*)a;
            entry->type.len = d->uuidLength();
            entry->type.uuid = d->uuidData();
            entry->permissions = GATT_PERMIT_READ;
            entry->pValue = (uint8_t*)d->value();
            wch->kinds[i] = KIND_DESCRIPTOR;
          }
        }

        if (!ok ||
            GATTServApp_RegisterService(wch->table, n, GATT_MAX_ENCRYPT_KEY_SIZE, &bleServiceCallbacks) != SUCCESS) {
          bleFreeService(wch);
          bleSyncOk = false;
          continue;
        }
        bleServices.add(wch);

        // the stack's handles, where ArduinoBLE has its own
        service->setHandles(wch->table[0].handle, wch->table[n - 1].handle);
        for (uint16_t i = 0; i < n; i++) {
          if (wch->kinds[i] == KIND_CHAR_DECL) {
            ((BLELocalCharacteristic*)wch->owners[i])->setHandle(wch->table[i].handle);
          }
        }
      }
      break;
    }

    case EVENT_READ: {
      BLEWchService* wch = event.service;
      BLELocalAttribute* a = wch->owners[event.index];
      const uint8_t* value = NULL;
      int valueLength = 0;
      uint8_t cccd[2];

      switch (wch->kinds[event.index]) {
        case KIND_CHAR_VALUE: {
          BLELocalCharacteristic* c = (BLELocalCharacteristic*)a;
          // the BLERead event first: its handler may write a value of another length
          c->readValue(device, 0, event.value, 0);
          value = c->value();
          valueLength = c->valueLength();
          break;
        }
        case KIND_CCCD: {
          uint16_t cfg = GATTServApp_ReadCharCfg(connectionHandle, (gattCharCfg_t*)event.attr->pValue);
          cccd[0] = LO_UINT16(cfg);
          cccd[1] = HI_UINT16(cfg);
          value = cccd;
          valueLength = 2;
          break;
        }
        case KIND_DESCRIPTOR: {
          BLELocalDescriptor* d = (BLELocalDescriptor*)a;
          value = d->value();
          valueLength = d->valueSize();
          break;
        }
        default:
          event.status = ATT_ERR_READ_NOT_PERMITTED;
          return;
      }
      if (event.offset > valueLength) {
        event.status = ATT_ERR_INVALID_OFFSET;
        return;
      }
      uint16_t n = min((int)event.maxLen, valueLength - event.offset);
      if (n > 0) {
        memcpy(event.value, value + event.offset, n);
      }
      *event.length = n;
      event.status = SUCCESS;
      return;
    }

    case EVENT_WRITE: {
      BLEWchService* wch = event.service;
      BLELocalAttribute* a = wch->owners[event.index];

      switch (wch->kinds[event.index]) {
        case KIND_CHAR_VALUE: {
          BLELocalCharacteristic* c = (BLELocalCharacteristic*)a;
          if (event.offset == 0) {
            c->writeValue(device, event.value, event.len);
          } else {
            // a part of a long write (Prepare/Execute Write): the value so far, then this part
            if (event.offset > c->valueLength() || event.offset >= c->valueSize()) {
              event.status = ATT_ERR_INVALID_OFFSET;
              return;
            }
            int total = min((int)(event.offset + event.len), c->valueSize());
            uint8_t* combined = (uint8_t*)malloc(total);
            if (combined == NULL) {
              event.status = ATT_ERR_INSUFFICIENT_RESOURCES;
              return;
            }
            memcpy(combined, c->value(), event.offset);
            memcpy(combined + event.offset, event.value, total - event.offset);
            c->writeValue(device, combined, total);
            free(combined);
          }
          event.status = SUCCESS;
          return;
        }
        case KIND_CCCD: {
          BLELocalCharacteristic* c = (BLELocalCharacteristic*)wch->owners[event.index - 1];
          // the characteristic is the entry before its descriptors' first
          for (int i = event.index - 1; i > 0; i--) {
            if (wch->kinds[i] == KIND_CHAR_VALUE) {
              c = (BLELocalCharacteristic*)wch->owners[i];
              break;
            }
          }
          if (event.offset != 0) {
            event.status = ATT_ERR_ATTR_NOT_LONG;
            return;
          }
          if (event.len != 2) {
            event.status = ATT_ERR_INVALID_VALUE_SIZE;
            return;
          }
          uint16_t cfg = BUILD_UINT16(event.value[0], event.value[1]);
          uint16_t valid = ((c->properties() & BLENotify) ? GATT_CLIENT_CFG_NOTIFY : 0) |
                           ((c->properties() & BLEIndicate) ? GATT_CLIENT_CFG_INDICATE : 0);
          if (cfg & ~valid) {
            event.status = ATT_ERR_CCCD_IMPROPERLY_CONFIGURED;
            return;
          }
          // older GATTServApp versions only accept exactly validCfg (or 0)
          gattCharCfg_t* table = (gattCharCfg_t*)event.attr->pValue;
          event.status = GATTServApp_ProcessCCCWriteReq(connectionHandle, event.attr, event.value, event.len,
                                                        event.offset, cfg ? cfg : valid);
          if (event.status == SUCCESS) {
            // BLESubscribed/BLEUnsubscribed, like ArduinoBLE's ATT server
            c->writeCccdValue(device, GATTServApp_ReadCharCfg(connectionHandle, table));
          }
          return;
        }
        default:
          event.status = ATT_ERR_WRITE_NOT_PERMITTED;
          return;
      }
    }

    case EVENT_GATT_MESSAGE: {
      gattMsgEvent_t* msg = event.msg;
      uint8_t status = msg->hdr.status;
      bool complete = status == bleProcedureComplete;

      switch (msg->method) {
        case ATT_MTU_UPDATED_EVENT:
          if (peerIndex >= 0) {
            _peers[peerIndex].mtu = msg->msg.mtuEvt.MTU;
          }
          return;

        case ATT_HANDLE_VALUE_CFM:
          _cnf = true;
          return;

        case ATT_HANDLE_VALUE_NOTI:
        case ATT_HANDLE_VALUE_IND: {
          // a notification or indication of a peripheral, like ArduinoBLE's handleNotifyOrInd()
          attHandleValueNoti_t* noti = &msg->msg.handleValueNoti;
          // found first: the BLEUpdated handler may disconnect (BLE.disconnect()),
          // which deletes the remote device with its services
          BLERemoteCharacteristic* updated = NULL;
          if (peerIndex >= 0 && _peers[peerIndex].device != NULL) {
            BLERemoteDevice* remote = _peers[peerIndex].device;
            for (unsigned int s = 0; s < remote->serviceCount() && updated == NULL; s++) {
              BLERemoteService* service = remote->service(s);
              for (unsigned int c = 0; c < service->characteristicCount(); c++) {
                if (service->characteristic(c)->valueHandle() == noti->handle) {
                  updated = service->characteristic(c);
                  break;
                }
              }
            }
          }
          if (updated != NULL) {
            updated->writeValue(device, noti->pValue, noti->len);
          }
          if (msg->method == ATT_HANDLE_VALUE_IND) {
            ATT_HandleValueCfm(msg->connHandle);
          }
          return;
        }

        default:
          break;
      }

      // the answer to the client's procedure
      if (bleProc.kind == PROC_NONE || !bleProc.sent || bleProc.done || msg->connHandle != bleProc.connHandle) {
        return;
      }
      switch (msg->method) {
        case ATT_ERROR_RSP: {
          bleProc.attError = msg->msg.errorRsp.errCode;
          // "not found" ends a discovery; an MTU exchange the server doesn't know is no failure
          bool discovery = bleProc.kind == PROC_SERVICES || bleProc.kind == PROC_CHARACTERISTICS ||
                           bleProc.kind == PROC_DESCRIPTORS;
          bleProcFinish((discovery && bleProc.attError == ATT_ERR_ATTR_NOT_FOUND) || bleProc.kind == PROC_MTU);
          break;
        }
        case ATT_EXCHANGE_MTU_RSP:
          if (bleProc.kind == PROC_MTU) {
            bleProcFinish(true);
          }
          break;
        case ATT_READ_BY_GRP_TYPE_RSP:
          if (bleProc.kind == PROC_SERVICES) {
            attReadByGrpTypeRsp_t* rsp = &msg->msg.readByGrpTypeRsp;
            for (uint16_t i = 0; status == SUCCESS && i < rsp->numGrps; i++) {
              const uint8_t* p = rsp->pDataList + i * rsp->len;
              uint8_t uuidLen = rsp->len - 4;
              if (bleProc.serviceUuid != NULL && (uuidLen != bleProc.serviceUuid->length() ||
                                                  memcmp(p + 4, bleProc.serviceUuid->data(), uuidLen) != 0)) {
                continue;
              }
              BLERemoteService* service =
                new BLERemoteService(p + 4, uuidLen, BUILD_UINT16(p[0], p[1]), BUILD_UINT16(p[2], p[3]));
              if (service == NULL) {
                bleProcFinish(false);
                break;
              }
              bleProc.device->addService(service);
            }
            if (!bleProc.done && (complete || status != SUCCESS)) {
              bleProcFinish(complete);
            }
          }
          break;
        case ATT_READ_BY_TYPE_RSP:
          if (bleProc.kind == PROC_CHARACTERISTICS) {
            attReadByTypeRsp_t* rsp = &msg->msg.readByTypeRsp;
            for (uint16_t i = 0; status == SUCCESS && i < rsp->numPairs; i++) {
              const uint8_t* p = rsp->pDataList + i * rsp->len;
              BLERemoteCharacteristic* characteristic =
                new BLERemoteCharacteristic(p + 5, rsp->len - 5, bleProc.connHandle, BUILD_UINT16(p[0], p[1]), p[2],
                                            BUILD_UINT16(p[3], p[4]));
              if (characteristic == NULL) {
                bleProcFinish(false);
                break;
              }
              bleProc.service->addCharacteristic(characteristic);
            }
            if (!bleProc.done && (complete || status != SUCCESS)) {
              bleProcFinish(complete);
            }
          }
          break;
        case ATT_FIND_INFO_RSP:
          if (bleProc.kind == PROC_DESCRIPTORS) {
            attFindInfoRsp_t* rsp = &msg->msg.findInfoRsp;
            // format 0x01: handles with 16-bit UUIDs, 0x02: with 128-bit UUIDs
            int size = rsp->format == 0x01 ? 4 : 18;
            for (uint16_t i = 0; status == SUCCESS && i < rsp->numInfo; i++) {
              const uint8_t* p = rsp->pInfo + i * size;
              BLERemoteDescriptor* descriptor =
                new BLERemoteDescriptor(p + 2, size - 2, bleProc.connHandle, BUILD_UINT16(p[0], p[1]));
              if (descriptor == NULL) {
                bleProcFinish(false);
                break;
              }
              bleProc.characteristic->addDescriptor(descriptor);
            }
            if (!bleProc.done && (complete || status != SUCCESS)) {
              bleProcFinish(complete);
            }
          }
          break;
        case ATT_READ_RSP:
          if (bleProc.kind == PROC_READ) {
            if (status == SUCCESS) {
              int n = min((int)msg->msg.readRsp.len, bleProc.bufferSize);
              memcpy(bleProc.buffer, msg->msg.readRsp.pValue, n);
              bleProc.valueLength = n;
            }
            bleProcFinish(status == SUCCESS);
          }
          break;
        case ATT_WRITE_RSP:
          if (bleProc.kind == PROC_WRITE) {
            bleProcFinish(status == SUCCESS);
          }
          break;
        default:
          break;
      }
      return;
    }

    case EVENT_PAIR_STATE:
      // In a new pairing BONDED comes as soon as this side encrypts, before the
      // keys are distributed and the peer accepts encrypted requests: wait for
      // COMPLETE. With a bond only BONDED comes; if it failed (the peer lost its
      // bond), the stack starts a new pairing when that is allowed.
      if (event.state == GAPBOND_PAIRING_STATE_STARTED) {
        blePairingNew = true;
      } else if (event.state == GAPBOND_PAIRING_STATE_COMPLETE ||
                 (event.state == GAPBOND_PAIRING_STATE_BONDED && !blePairingNew &&
                  (event.status == SUCCESS || !bleStackPairable()))) {
        blePairingDone = true;
      }
      if (event.state == GAPBOND_PAIRING_STATE_BOND_SAVED && event.status == SUCCESS && peerIndex >= 0 &&
          _peers[peerIndex].role == 0x00) {
        bleCompleteScBond(connectionHandle);
      }
      return;

    default:
      return;
  }
}

void ATTClass::removeConnection(uint16_t handle, uint8_t /*reason*/)
{
  int peerIndex = -1;
  int centralCount = 0;  // connections where we're the peripheral

  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle == handle) {
      peerIndex = i;
    }

    if (_peers[i].connectionHandle != 0xffff && _peers[i].role == 0x01) {
      centralCount++;
    }
  }

  if (peerIndex == -1) {
    // bail not found
    return;
  }

  BLEDevice bleDevice(_peers[peerIndex].addressType, _peers[peerIndex].address);

  // subscriptions are a central's: clear the CCCD values when the last one
  // leaves (a connection to a peripheral doesn't keep them)
  if (_peers[peerIndex].role == 0x01 && centralCount == 1) {
    for (uint16_t i = 0; i < GATT.attributeCount(); i++) {
      BLELocalAttribute* attribute = GATT.attribute(i);

      if (attribute->type() == BLETypeCharacteristic) {
        BLELocalCharacteristic* characteristic = (BLELocalCharacteristic*)attribute;

        characteristic->writeCccdValue(bleDevice, 0x0000);
      }
    }

    _longWriteHandle = 0x0000;
    _longWriteValueLength = 0;
  }

  if (_eventHandlers[BLEDisconnected]) {
    _eventHandlers[BLEDisconnected](bleDevice);
  }

  bleProcConnectionDown(handle);

  _peers[peerIndex].connectionHandle = 0xffff;
  _peers[peerIndex].role = 0x00;
  _peers[peerIndex].addressType = 0x00;
  memset(_peers[peerIndex].address, 0x00, sizeof(_peers[peerIndex].address));
  _peers[peerIndex].mtu = 23;
  _peers[peerIndex].encryption = PEER_ENCRYPTION::NO_ENCRYPTION;
  _peers[peerIndex].IOCap[0] = 0;
  _peers[peerIndex].IOCap[1] = 0;
  _peers[peerIndex].IOCap[2] = 0;

  if (_peers[peerIndex].device) {
    delete _peers[peerIndex].device;
  }
  _peers[peerIndex].device = NULL;
}

uint16_t ATTClass::connectionHandle(uint8_t addressType, const uint8_t address[6]) const
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle != 0xffff && _peers[i].addressType == addressType &&
        memcmp(_peers[i].address, address, 6) == 0) {
      return _peers[i].connectionHandle;
    }
  }

  return 0xffff;
}

BLERemoteDevice* ATTClass::device(uint8_t addressType, const uint8_t address[6]) const
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle != 0xffff && _peers[i].addressType == addressType &&
        memcmp(_peers[i].address, address, 6) == 0) {
      return _peers[i].device;
    }
  }

  return NULL;
}

bool ATTClass::connected() const
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle != 0xffff) {
      return true;
    }
  }

  return false;
}

bool ATTClass::connected(uint8_t addressType, const uint8_t address[6]) const
{
  return (connectionHandle(addressType, address) != 0xffff);
}

bool ATTClass::connected(uint16_t handle) const
{
  HCI.poll();

  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle == handle) {
      return true;
    }
  }

  return false;
}

bool ATTClass::paired() const
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle != 0xffff && (_peers[i].encryption & PEER_ENCRYPTION::ENCRYPTED_AES) > 0) {
      return true;
    }
  }
  return false;
}

bool ATTClass::paired(uint16_t handle) const
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle != handle) {
      continue;
    }
    return (_peers[i].encryption & PEER_ENCRYPTION::ENCRYPTED_AES) > 0;
  }
  return false;  // unknown handle
}

uint16_t ATTClass::mtu(uint16_t handle) const
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle == handle) {
      return _peers[i].mtu;
    }
  }

  return 23;
}

bool ATTClass::disconnect()
{
  int numDisconnects = 0;

  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle == 0xffff) {
      continue;
    }

    if (HCI.disconnect(_peers[i].connectionHandle) != 0) {
      continue;
    }

    numDisconnects++;

    BLEDevice bleDevice(_peers[i].addressType, _peers[i].address);

    // clear CCCD values on disconnect
    for (uint16_t att = 0; att < GATT.attributeCount(); att++) {
      BLELocalAttribute* attribute = GATT.attribute(att);

      if (attribute->type() == BLETypeCharacteristic) {
        BLELocalCharacteristic* characteristic = (BLELocalCharacteristic*)attribute;

        characteristic->writeCccdValue(bleDevice, 0x0000);
      }
    }

    _longWriteHandle = 0x0000;
    _longWriteValueLength = 0;

    bleProcConnectionDown(_peers[i].connectionHandle);

    _peers[i].connectionHandle = 0xffff;
    _peers[i].role = 0x00;
    _peers[i].addressType = 0x00;
    memset(_peers[i].address, 0x00, sizeof(_peers[i].address));
    memset(_peers[i].resolvedAddress, 0x00, sizeof(_peers[i].resolvedAddress));
    _peers[i].mtu = 23;
    _peers[i].encryption = PEER_ENCRYPTION::NO_ENCRYPTION;

    if (_peers[i].device) {
      delete _peers[i].device;
    }
    _peers[i].device = NULL;
  }

  return (numDisconnects > 0);
}

BLEDevice ATTClass::central()
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle == 0xffff || _peers[i].role != 0x01) {
      continue;
    }

    return BLEDevice(_peers[i].addressType, _peers[i].address);
  }

  return BLEDevice();
}

// sends a notification or indication to each subscribed central; true if one got it
// the length sent (the MTU can change while it waits), -1: not sent
static int bleSendValue(uint16_t connHandle, uint8_t opcode, uint16_t handle, const uint8_t* value, int length,
                        uint16_t mtu, volatile bool* cnf) {
  gattCharCfg_t* ccc = bleCccTable(handle);
  if (ccc == NULL) {
    return -1;
  }
  uint16_t cfg = GATTServApp_ReadCharCfg(connHandle, ccc);
  if (!(cfg & (opcode == ATT_HANDLE_VALUE_NOTI ? GATT_CLIENT_CFG_NOTIFY : GATT_CLIENT_CFG_INDICATE))) {
    return -1;
  }
  uint16_t len = min(length, mtu - 3);
  // in a handler the stack is busy: send once, don't wait
  bool canWait = !bleStackBusy();
  uint32_t start = millis();
  // notification and indication have the same layout. The value is copied once, before the
  // stack runs: a central's write during a retry changes the characteristic's buffer.
  attHandleValueNoti_t msg;
  msg.handle = handle;
  msg.len = len;
  msg.pValue = NULL;
  uint8_t* copy = NULL;  // the value, while the stack has no buffer for it
  for (;;) {
    bStatus_t status;
    if (msg.pValue == NULL) {
      msg.pValue = (uint8_t*)GATT_bm_alloc(connHandle, opcode, len, NULL, 0);
      if (msg.pValue != NULL) {
        memcpy(msg.pValue, value, len);
      }
    }
    if (msg.pValue == NULL) {
      status = bleNoResources;
    } else if (opcode == ATT_HANDLE_VALUE_NOTI) {
      status = GATT_Notification(connHandle, &msg, FALSE);
    } else {
      *cnf = false;
      status = GATT_Indication(connHandle, (attHandleValueInd_t*)&msg, FALSE, bleStackTaskId());
    }
    if (status == SUCCESS) {
      free(copy);
      return len;  // the stack owns the buffer now
    }
    if (!canWait || status == bleNotConnected || !bleUp(connHandle) || millis() - start > 100) {
      if (msg.pValue != NULL) {
        GATT_bm_free((gattMsg_t*)&msg, opcode);
      }
      free(copy);
      return -1;
    }
    if (msg.pValue == NULL && copy == NULL) {
      copy = (uint8_t*)malloc(len + 1);  // + 1: not NULL for an empty value
      if (copy == NULL) {
        return -1;
      }
      memcpy(copy, value, len);
      value = copy;
    }
    // TX buffers full, or the last indication isn't confirmed yet: let the stack run, then retry
    bleStackProcess();
  }
}

int ATTClass::handleNotify(uint16_t handle, const uint8_t* value, int length)
{
  int numNotifications = 0;
  int sent = length;

  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle == 0xffff || _peers[i].role != 0x01) {
      continue;
    }

    int n = bleSendValue(_peers[i].connectionHandle, ATT_HANDLE_VALUE_NOTI, handle, value, length,
                         _peers[i].mtu, &_cnf);
    if (n >= 0) {
      sent = n;
      numNotifications++;
    }
  }

  return (numNotifications > 0) ? sent : 0;
}

int ATTClass::handleInd(uint16_t handle, const uint8_t* value, int length)
{
  int numIndications = 0;
  int sent = length;

  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle == 0xffff || _peers[i].role != 0x01) {
      continue;
    }

    uint16_t connHandle = _peers[i].connectionHandle;
    int n = bleSendValue(connHandle, ATT_HANDLE_VALUE_IND, handle, value, length, _peers[i].mtu, &_cnf);
    if (n < 0) {
      continue;
    }
    sent = n;
    numIndications++;

    // like ArduinoBLE: wait for the confirmation (not inside the stack's callbacks)
    uint32_t start = millis();
    while (!_cnf && !bleStackBusy() && bleUp(connHandle) && millis() - start < 30000) {
      bleStackProcess();
    }
  }

  return (numIndications > 0) ? sent : 0;
}

void ATTClass::setEventHandler(BLEDeviceEvent event, BLEDeviceEventHandler eventHandler)
{
  if (event < (sizeof(_eventHandlers) / (sizeof(_eventHandlers[0])))) {
    _eventHandlers[event] = eventHandler;
  }
}

int ATTClass::readReq(uint16_t connectionHandle, uint16_t handle, uint8_t responseBuffer[])
{
  for (int attempt = 0; attempt < 2; attempt++) {
    if (bleStackBusy() || !bleUp(connectionHandle)) {
      return 0;
    }
    if (!bleProcStart(PROC_READ, connectionHandle)) {
      return 0;
    }
    bleProc.buffer = &responseBuffer[1];
    bleProc.bufferSize = 255;  // ArduinoBLE's buffers have 256 bytes
    attReadReq_t req;
    req.handle = handle;
    if (bleProcSend(_timeout, [&]() { return GATT_ReadCharValue(connectionHandle, &req, bleStackTaskId()); }) !=
        SUCCESS) {
      return 0;
    }
    bool ok = bleProcWait(_timeout);
    if (ok) {
      responseBuffer[0] = ATT_OP_READ_RESP;
      return 1 + bleProc.valueLength;
    }
    if (bleProc.attError == 0) {
      return 0;  // no answer
    }
    // pairing, when the peripheral asks for it
    if (attempt == 0 && bleSecurityError(bleProc.attError) && bleSecure(connectionHandle)) {
      continue;
    }
    responseBuffer[0] = ATT_OP_ERROR;
    responseBuffer[1] = ATT_OP_READ_REQ;
    responseBuffer[2] = LO_UINT16(handle);
    responseBuffer[3] = HI_UINT16(handle);
    responseBuffer[4] = bleProc.attError;
    return 5;
  }
  return 0;
}

int ATTClass::writeReq(uint16_t connectionHandle, uint16_t handle, const uint8_t* data, uint8_t dataLen,
                       uint8_t responseBuffer[])
{
  for (int attempt = 0; attempt < 2; attempt++) {
    if (bleStackBusy() || !bleUp(connectionHandle)) {
      return 0;
    }
    if (!bleProcStart(PROC_WRITE, connectionHandle)) {
      return 0;
    }
    attWriteReq_t req;
    req.handle = handle;
    req.len = dataLen;
    req.sig = FALSE;
    req.cmd = FALSE;
    bStatus_t status = bleProcSend(_timeout, [&]() {
      req.pValue = (uint8_t*)GATT_bm_alloc(connectionHandle, ATT_WRITE_REQ, dataLen, NULL, 0);
      if (req.pValue == NULL) {
        return (bStatus_t)bleNoResources;
      }
      memcpy(req.pValue, data, dataLen);
      bStatus_t s = GATT_WriteCharValue(connectionHandle, &req, bleStackTaskId());
      if (s != SUCCESS) {
        GATT_bm_free((gattMsg_t*)&req, ATT_WRITE_REQ);
      }
      return s;
    });
    if (status != SUCCESS) {
      return 0;
    }
    if (bleProcWait(_timeout)) {
      responseBuffer[0] = ATT_OP_WRITE_RESP;
      return 1;
    }
    if (bleProc.attError == 0) {
      return 0;  // no answer
    }
    if (attempt == 0 && bleSecurityError(bleProc.attError) && bleSecure(connectionHandle)) {
      continue;
    }
    // ArduinoBLE's callers have 4 bytes for the response
    responseBuffer[0] = ATT_OP_ERROR;
    responseBuffer[1] = ATT_OP_WRITE_REQ;
    responseBuffer[2] = LO_UINT16(handle);
    responseBuffer[3] = HI_UINT16(handle);
    return 4;
  }
  return 0;
}

void ATTClass::writeCmd(uint16_t connectionHandle, uint16_t handle, const uint8_t* data, uint8_t dataLen)
{
  if (!bleUp(connectionHandle)) {
    return;
  }
  bool canWait = !bleStackBusy();
  uint32_t start = millis();
  for (;;) {
    attWriteReq_t req;
    req.handle = handle;
    req.len = dataLen;
    req.sig = FALSE;
    req.cmd = TRUE;
    req.pValue = (uint8_t*)GATT_bm_alloc(connectionHandle, ATT_WRITE_REQ, dataLen, NULL, 0);
    bStatus_t status = bleNoResources;
    if (req.pValue != NULL) {
      memcpy(req.pValue, data, dataLen);
      status = GATT_WriteNoRsp(connectionHandle, &req);
      if (status != SUCCESS) {
        GATT_bm_free((gattMsg_t*)&req, ATT_WRITE_REQ);
      }
    }
    if (status == SUCCESS || !canWait || !bleUp(connectionHandle) || millis() - start > _timeout) {
      return;
    }
    bleStackProcess();
  }
}

int ATTClass::setPeerEncryption(uint16_t connectionHandle, uint8_t encryption)
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle != connectionHandle) {
      continue;
    }
    _peers[i].encryption = encryption;
    return 1;
  }
  return 0;
}

uint8_t ATTClass::getPeerEncryption(uint16_t connectionHandle)
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle != connectionHandle) {
      continue;
    }
    return _peers[i].encryption;
  }
  return 0;
}

uint16_t ATTClass::getPeerEncrptingConnectionHandle()
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if ((_peers[i].encryption & PEER_ENCRYPTION::REQUESTED_ENCRYPTION) > 0) {
      return _peers[i].connectionHandle;
    }
  }
  return ATT_MAX_PEERS + 1;
}

int ATTClass::getPeerAddr(uint16_t connectionHandle, uint8_t peerAddr[])
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle != connectionHandle) {
      continue;
    }
    memcpy(peerAddr, _peers[i].address, 6);
    return 1;
  }
  return 0;
}

int ATTClass::getPeerAddrWithType(uint16_t connectionHandle, uint8_t peerAddr[])
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle != connectionHandle) {
      continue;
    }
    for (int k = 0; k < 6; k++) {
      peerAddr[6 - k] = _peers[i].address[k];
    }
    peerAddr[0] = _peers[i].addressType ? _peers[i].addressType : 0x00;
    return 1;
  }
  return 0;
}

int ATTClass::setPeerIOCap(uint16_t connectionHandle, uint8_t IOCap[])
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle != connectionHandle) {
      continue;
    }
    memcpy(_peers[i].IOCap, IOCap, 3);
    return 1;
  }
  return 0;
}

int ATTClass::getPeerIOCap(uint16_t connectionHandle, uint8_t IOCap[])
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle != connectionHandle) {
      continue;
    }
    memcpy(IOCap, _peers[i].IOCap, 3);
  }
  return 0;
}

int ATTClass::getPeerResolvedAddress(uint16_t connectionHandle, uint8_t resolvedAddress[])
{
  for (int i = 0; i < ATT_MAX_PEERS; i++) {
    if (_peers[i].connectionHandle != connectionHandle) {
      continue;
    }
    bool allZero = true;
    for (int k = 0; k < 6; k++) {
      if (_peers[i].resolvedAddress[k] != 0) {
        allZero = false;
        break;
      }
    }
    if (allZero) {
      return 0;
    }
    memcpy(resolvedAddress, _peers[i].resolvedAddress, 6);
    return 1;
  }
  return 0;
}

int ATTClass::processWriteBuffer()
{
  // the stack holds requests that need encryption itself (an ATT error, then
  // the central pairs and repeats the request)
  return 0;
}

/* the client's procedures */

bool ATTClass::exchangeMtu(uint16_t connectionHandle)
{
  if (bleStackBusy() || !bleUp(connectionHandle)) {
    return false;
  }
  if (!bleProcStart(PROC_MTU, connectionHandle)) {
    return false;
  }
  attExchangeMTUReq_t req;
  req.clientRxMTU = _maxMtu;
  if (bleProcSend(_timeout, [&]() { return GATT_ExchangeMTU(connectionHandle, &req, bleStackTaskId()); }) ==
      SUCCESS) {
    bleProcWait(_timeout);
  }
  // an MTU that was exchanged before (the stack refuses a second exchange) or a
  // peripheral that doesn't answer: go on with the MTU there is
  return bleUp(connectionHandle);
}

bool ATTClass::discoverServices(uint16_t connectionHandle, BLERemoteDevice* device, const char* serviceUuidFilter)
{
  BLEUuid serviceUuid(serviceUuidFilter);

  if (!bleProcStart(PROC_SERVICES, connectionHandle)) {
    return false;
  }
  bleProc.device = device;
  bleProc.serviceUuid = serviceUuidFilter != NULL ? &serviceUuid : NULL;
  if (bleProcSend(_timeout, [&]() { return GATT_DiscAllPrimaryServices(connectionHandle, bleStackTaskId()); }) !=
      SUCCESS) {
    return false;
  }
  return bleProcWait(_timeout);
}

bool ATTClass::discoverCharacteristics(uint16_t connectionHandle, BLERemoteDevice* device)
{
  int serviceCount = device->serviceCount();

  for (int i = 0; i < serviceCount; i++) {
    BLERemoteService* service = device->service(i);
    if (service->characteristicCount() > 0) {
      continue;  // found before (a discovery of another service)
    }

    if (!bleProcStart(PROC_CHARACTERISTICS, connectionHandle)) {
      return false;
    }
    bleProc.service = service;
    if (bleProcSend(_timeout, [&]() {
          return GATT_DiscAllChars(connectionHandle, service->startHandle(), service->endHandle(), bleStackTaskId());
        }) != SUCCESS) {
      return false;
    }
    if (!bleProcWait(_timeout)) {
      return false;
    }
  }

  return true;
}

bool ATTClass::discoverDescriptors(uint16_t connectionHandle, BLERemoteDevice* device)
{
  int serviceCount = device->serviceCount();

  for (int i = 0; i < serviceCount; i++) {
    BLERemoteService* service = device->service(i);

    uint16_t serviceEndHandle = service->endHandle();

    int characteristicCount = service->characteristicCount();

    for (int j = 0; j < characteristicCount; j++) {
      BLERemoteCharacteristic* characteristic = service->characteristic(j);
      BLERemoteCharacteristic* nextCharacteristic =
        (j == (characteristicCount - 1)) ? NULL : service->characteristic(j + 1);

      if (characteristic->descriptorCount() > 0) {
        continue;  // found before
      }

      // the descriptors are between the value and the next characteristic's declaration
      uint16_t reqStartHandle = characteristic->valueHandle() + 1;
      uint16_t reqEndHandle = nextCharacteristic ? nextCharacteristic->startHandle() - 1 : serviceEndHandle;

      if (reqStartHandle > reqEndHandle || reqStartHandle == 0) {
        continue;
      }

      if (!bleProcStart(PROC_DESCRIPTORS, connectionHandle)) {
        return false;
      }
      bleProc.characteristic = characteristic;
      if (bleProcSend(_timeout, [&]() {
            return GATT_DiscAllCharDescs(connectionHandle, reqStartHandle, reqEndHandle, bleStackTaskId());
          }) != SUCCESS) {
        return false;
      }
      if (!bleProcWait(_timeout)) {
        return false;
      }
    }
  }

  return true;
}

// ArduinoBLE's ATT protocol: the stack has its own

void ATTClass::error(uint16_t /*connectionHandle*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void ATTClass::mtuReq(uint16_t /*connectionHandle*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

int ATTClass::mtuReq(uint16_t /*connectionHandle*/, uint16_t /*mtu*/, uint8_t /*responseBuffer*/[])
{
  return 0;
}

void ATTClass::mtuResp(uint16_t /*connectionHandle*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void ATTClass::findInfoReq(uint16_t /*connectionHandle*/, uint16_t /*mtu*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

int ATTClass::findInfoReq(uint16_t /*connectionHandle*/, uint16_t /*startHandle*/, uint16_t /*endHandle*/,
                          uint8_t /*responseBuffer*/[])
{
  return 0;
}

void ATTClass::findInfoResp(uint16_t /*connectionHandle*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void ATTClass::findByTypeReq(uint16_t /*connectionHandle*/, uint16_t /*mtu*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void ATTClass::readByTypeReq(uint16_t /*connectionHandle*/, uint16_t /*mtu*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

int ATTClass::readByTypeReq(uint16_t /*connectionHandle*/, uint16_t /*startHandle*/, uint16_t /*endHandle*/,
                            uint16_t /*type*/, uint8_t /*responseBuffer*/[])
{
  return 0;
}

void ATTClass::readByTypeResp(uint16_t /*connectionHandle*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void ATTClass::readOrReadBlobReq(uint16_t /*connectionHandle*/, uint16_t /*mtu*/, uint8_t /*opcode*/,
                                 uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void ATTClass::readResp(uint16_t /*connectionHandle*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void ATTClass::readByGroupReq(uint16_t /*connectionHandle*/, uint16_t /*mtu*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

int ATTClass::readByGroupReq(uint16_t /*connectionHandle*/, uint16_t /*startHandle*/, uint16_t /*endHandle*/,
                             uint16_t /*uuid*/, uint8_t /*responseBuffer*/[])
{
  return 0;
}

void ATTClass::readByGroupResp(uint16_t /*connectionHandle*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void ATTClass::writeReqOrCmd(uint16_t /*connectionHandle*/, uint16_t /*mtu*/, uint8_t /*op*/, uint8_t /*dlen*/,
                             uint8_t /*data*/[])
{
}

void ATTClass::writeResp(uint16_t /*connectionHandle*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void ATTClass::prepWriteReq(uint16_t /*connectionHandle*/, uint16_t /*mtu*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void ATTClass::execWriteReq(uint16_t /*connectionHandle*/, uint16_t /*mtu*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void ATTClass::handleNotifyOrInd(uint16_t /*connectionHandle*/, uint8_t /*opcode*/, uint8_t /*dlen*/,
                                 uint8_t /*data*/[])
{
}

void ATTClass::handleCnf(uint16_t /*connectionHandle*/, uint8_t /*dlen*/, uint8_t /*data*/[])
{
}

void ATTClass::sendError(uint16_t /*connectionHandle*/, uint8_t /*opcode*/, uint16_t /*handle*/, uint8_t /*code*/)
{
}

int ATTClass::sendReq(uint16_t /*connectionHandle*/, void* /*requestBuffer*/, int /*requestLength*/,
                      uint8_t /*responseBuffer*/[])
{
  return 0;
}

#if !defined(FAKE_ATT)
ATTClass ATTObj;
ATTClass& ATT = ATTObj;
#endif

#endif  // ARDUINOBLE_WCH
