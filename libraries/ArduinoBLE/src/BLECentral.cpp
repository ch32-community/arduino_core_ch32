/*
  ArduinoBLE for the CH32V208: the central role on WCH's GAPRole central and GATT
  client. One connection to a peripheral (besides the peripheral role's
  connection to a central).

  Scanning reports a device once it has its advertisement and, for scannable
  advertisements, its scan response, like ArduinoBLE. The GATT client procedures
  block until the peripheral answered, running the stack meanwhile; they can't be
  used inside the event handlers (the stack is busy then).
*/

#if defined(CH32V20x_D8W)

#include "BLELocalDevice.h"
#include "BLEUuid.h"
#include "local/BLEStack.h"
#include "local/BLEStackWch.h"
#include "remote/BLEClient.h"
#include "remote/BLERemoteAttribute.h"

// scan interval and window in units of 0.625 ms: scan all the time
#define SCAN_INTERVAL 16
#define SCAN_WINDOW 16

// connection parameters for connect(), unless BLE.setConnectionInterval() set them
#define CONN_INTERVAL_MIN 12      // 15 ms
#define CONN_INTERVAL_MAX 24      // 30 ms
#define CONN_SUPERVISION_TIMEOUT 400  // 4 s

#define PENDING_NUM 8    // devices waiting for their scan response
// devices already reported (scan without duplicates); beyond that, the oldest are reported again
#ifndef ARDUINOBLE_SCAN_DEVICES
#define ARDUINOBLE_SCAN_DEVICES 128
#endif
#define REPORTED_NUM ARDUINOBLE_SCAN_DEVICES
#define AVAILABLE_NUM 4  // devices for BLE.available()

/* state */

static bool bleCentralStarted = false;
static unsigned long bleClientTimeout = 5000;

// scanning
enum { FILTER_NONE, FILTER_NAME, FILTER_UUID, FILTER_ADDRESS };
static bool bleScanWanted = false;
static bool bleScanRunning = false;
static bool bleScanWithDuplicates = false;
static uint8_t bleScanFilter = FILTER_NONE;
static String bleScanFilterText;
static uint8_t bleScanFilterAddress[B_ADDR_LEN];

static BLEDevice bleWaiting[PENDING_NUM];
static uint8_t blePendingAdvertisements[PENDING_NUM];
static bool blePendingUsed[PENDING_NUM];
static uint8_t blePendingNext = 0;

static uint8_t bleReported[REPORTED_NUM][B_ADDR_LEN];
static uint16_t bleReportedCount = 0;
static uint16_t bleReportedNext = 0;

static BLEDevice bleAvailable[AVAILABLE_NUM];
static uint8_t bleAvailableHead = 0;
static uint8_t bleAvailableCount = 0;

// the connection
static uint16_t bleConnHandle = BLE_NO_CONNECTION;
static BLEDevice blePeer;
static uint16_t bleMtu = ATT_MTU_SIZE;
static bool bleConnecting = false;
static uint8_t bleConnectStatus = SUCCESS;
static int bleRssi = 127;
static bool bleRssiPending = false;
static BLEPtrList<BLERemoteService *> *bleDatabase = NULL;

// the running GATT client procedure (one at a time)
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
  uint8_t attError;
  uint16_t connHandle;
  BLEPtrList<BLERemoteService *> *services;  // PROC_SERVICES: found services
  BLERemoteService *service;                 // PROC_CHARACTERISTICS
  BLERemoteCharacteristic *characteristic;   // PROC_DESCRIPTORS
  BLERemoteValue *value;                     // PROC_READ
  int valueLength;                           // PROC_READ: bytes so far
  uint8_t *buffer;                           // PROC_READ: collected bytes
  int bufferSize;
} bleProc;

/* scanning */

static bool bleSameAddress(const uint8_t *a, const uint8_t *b) {
  return memcmp(a, b, B_ADDR_LEN) == 0;
}

static bool bleScanMatches(const BLEDevice &device) {
  switch (bleScanFilter) {
    case FILTER_NAME:
      return device.hasLocalName() && device.localName() == bleScanFilterText;
    case FILTER_ADDRESS:
      return bleSameAddress(device.addressData(), bleScanFilterAddress);
    case FILTER_UUID: {
      BLEUuid wanted(bleScanFilterText.c_str());
      for (int i = 0; i < device.advertisedServiceUuidCount(); i++) {
        String uuid = device.advertisedServiceUuid(i);
        BLEUuid have(uuid.c_str());
        if (wanted.equals(have.data(), have.length())) {
          return true;
        }
      }
      return false;
    }
    default:
      return true;
  }
}

static bool bleAlreadyReported(const uint8_t *address) {
  for (unsigned int i = 0; i < bleReportedCount; i++) {
    if (bleSameAddress(bleReported[i], address)) {
      return true;
    }
  }
  return false;
}

static void bleReport(const BLEDevice &device) {
  if (!bleScanMatches(device)) {
    return;
  }
  if (!bleScanWithDuplicates) {
    if (bleAlreadyReported(device.addressData())) {
      return;
    }
    memcpy(bleReported[bleReportedNext], device.addressData(), B_ADDR_LEN);
    bleReportedNext = (bleReportedNext + 1) % REPORTED_NUM;
    if (bleReportedCount < REPORTED_NUM) {
      bleReportedCount++;
    }
  }
  // the newest devices for available(); the oldest is dropped when it's full
  uint8_t tail = (bleAvailableHead + bleAvailableCount) % AVAILABLE_NUM;
  bleAvailable[tail] = device;
  if (bleAvailableCount < AVAILABLE_NUM) {
    bleAvailableCount++;
  } else {
    bleAvailableHead = (bleAvailableHead + 1) % AVAILABLE_NUM;
  }
  bleStackDeviceEvent(BLEDiscovered, device);
}

static int blePendingFind(const uint8_t *address) {
  for (int i = 0; i < PENDING_NUM; i++) {
    if (blePendingUsed[i] && bleSameAddress(bleWaiting[i].addressData(), address)) {
      return i;
    }
  }
  return -1;
}

static int blePendingNew(uint8_t addressType, const uint8_t *address) {
  int slot = -1;
  for (int i = 0; i < PENDING_NUM; i++) {
    if (!blePendingUsed[i]) {
      slot = i;
      break;
    }
  }
  if (slot < 0) {
    // all in use: reuse the oldest slot (its scan response never came)
    slot = blePendingNext;
    blePendingNext = (blePendingNext + 1) % PENDING_NUM;
  }
  bleWaiting[slot] = BLEDevice(addressType, address);
  blePendingAdvertisements[slot] = 0;
  blePendingUsed[slot] = true;
  return slot;
}

static void bleDeviceInfo(gapDeviceInfoEvent_t *info) {
  if (!bleScanWanted) {
    return;
  }
  // a device that is already reported needs no scan response, unless duplicates are wanted
  if (!bleScanWithDuplicates && bleAlreadyReported(info->addr)) {
    return;
  }
  int slot = blePendingFind(info->addr);
  if (info->eventType == GAP_ADRPT_SCAN_RSP) {
    if (slot < 0) {
      return;  // no advertisement for it
    }
    bleWaiting[slot].setScanResponse(info->pEvtData, info->dataLen, info->rssi);
    blePendingUsed[slot] = false;
    bleReport(bleWaiting[slot]);
    return;
  }
  if (slot < 0) {
    slot = blePendingNew(info->addrType, info->addr);
  }
  bleWaiting[slot].setAdvertisement(info->eventType, info->pEvtData, info->dataLen, info->rssi);
  blePendingAdvertisements[slot]++;
  bool scannable = info->eventType == GAP_ADRPT_ADV_IND || info->eventType == GAP_ADRPT_ADV_SCAN_IND;
  // wait for the scan response of scannable devices, but not forever
  if (!scannable || blePendingAdvertisements[slot] > 2) {
    blePendingUsed[slot] = false;
    bleReport(bleWaiting[slot]);
  }
}

static bool bleScanStart(void) {
  if (bleScanRunning) {
    return true;
  }
  GAP_SetParamValue(TGAP_DISC_SCAN, 0);  // no timeout
  GAP_SetParamValue(TGAP_DISC_SCAN_INT, SCAN_INTERVAL);
  GAP_SetParamValue(TGAP_DISC_SCAN_WIND, SCAN_WINDOW);
  GAP_SetParamValue(TGAP_FILTER_ADV_REPORTS, FALSE);  // duplicates are filtered here
  if (GAPRole_CentralStartDiscovery(DEVDISC_MODE_ALL, TRUE, FALSE) != SUCCESS) {
    return false;
  }
  bleScanRunning = true;
  return true;
}

static void bleScanHalt(void) {
  if (!bleScanRunning) {
    return;
  }
  GAPRole_CentralCancelDiscovery();
  uint32_t start = millis();
  while (bleScanRunning && millis() - start < 500) {
    bleStackPollOnce();
  }
  bleScanRunning = false;
}

static int bleScanBegin(uint8_t filter, const String &text, bool withDuplicates) {
  if (!bleStackBegin() || !bleCentralStarted) {
    return 0;
  }
  bleScanFilter = filter;
  bleScanFilterText = text;
  bleScanWithDuplicates = withDuplicates;
  bleReportedCount = 0;
  bleReportedNext = 0;
  bleAvailableCount = 0;
  memset(blePendingUsed, 0, sizeof(blePendingUsed));
  bleScanWanted = true;
  return bleScanStart() ? 1 : 0;
}

/* the connection */

static void bleDatabaseClear(void) {
  if (bleDatabase == NULL) {
    return;
  }
  for (unsigned int i = 0; i < bleDatabase->size(); i++) {
    BLERemoteService *s = bleDatabase->get(i);
    s->disconnect();
    bleRemoteRelease(s);
  }
  delete bleDatabase;
  bleDatabase = NULL;
}

static void bleLinkEstablished(gapEstLinkReqEvent_t *event) {
  bleConnecting = false;
  bleConnectStatus = event->hdr.status;
  if (event->hdr.status != SUCCESS) {
    return;
  }
  bleConnHandle = event->connectionHandle;
  // keep the advertisement data of the device that was connected
  if (!bleSameAddress(blePeer.addressData(), event->devAddr)) {
    blePeer = BLEDevice(event->devAddrType, event->devAddr);
  }
  bleMtu = ATT_MTU_SIZE;
  bleRssi = 127;
  bleStackDeviceEvent(BLEConnected, blePeer);
}

static void bleLinkTerminated(gapTerminateLinkEvent_t *event) {
  if (event->connectionHandle != bleConnHandle) {
    return;
  }
  bleConnHandle = BLE_NO_CONNECTION;
  bleDatabaseClear();
  if (bleProc.kind != PROC_NONE) {
    bleProc.done = true;
    bleProc.ok = false;
  }
  bleStackDeviceEvent(BLEDisconnected, blePeer);
}

static void bleCentralEvent(gapRoleEvent_t *event) {
  switch (event->gap.opcode) {
    case GAP_DEVICE_INIT_DONE_EVENT:
      bleCentralStarted = true;
      break;
    case GAP_DEVICE_INFO_EVENT:
      bleDeviceInfo(&event->deviceInfo);
      break;
    case GAP_DEVICE_DISCOVERY_EVENT:
      bleScanRunning = false;
      // the scan ended by itself: go on scanning, unless a connection is made
      if (bleScanWanted && !bleConnecting) {
        bleScanStart();
      }
      break;
    case GAP_LINK_ESTABLISHED_EVENT:
      if (bleConnecting) {
        bleLinkEstablished(&event->linkCmpl);
      }
      break;
    case GAP_LINK_TERMINATED_EVENT:
      bleLinkTerminated(&event->linkTerminate);
      break;
    case GAP_LINK_PARAM_UPDATE_EVENT:
      if (event->linkUpdate.connectionHandle == bleConnHandle) {
        bleStackDeviceEvent(BLEConnectionParamsUpdated, blePeer);
      }
      break;
    default:
      break;
  }
}

static void bleCentralRssiRead(uint16_t connHandle, int8_t rssi) {
  if (connHandle == bleConnHandle) {
    bleRssi = rssi;
    bleRssiPending = false;
  }
}

static gapCentralRoleCB_t bleCentralCallbacks = {
  bleCentralRssiRead,
  bleCentralEvent,
  NULL,
};

/* GATT client procedures */

static void bleProcStart(uint8_t kind) {
  memset(&bleProc, 0, sizeof(bleProc));
  bleProc.kind = kind;
  bleProc.connHandle = bleConnHandle;
}

static void bleProcFinish(bool ok) {
  bleProc.done = true;
  bleProc.ok = ok;
}

// waits for the end of the procedure; false on failure or timeout
static bool bleProcWait(void) {
  uint32_t start = millis();
  while (!bleProc.done && bleConnHandle == bleProc.connHandle && millis() - start < bleClientTimeout) {
    bleStackPollOnce();
  }
  bool ok = bleProc.done && bleProc.ok;
  bleProc.kind = PROC_NONE;  // late answers are ignored
  return ok;
}

// sends a request, retrying while the stack has no buffer or another request is pending
template <typename F> static bStatus_t bleProcSend(F send) {
  uint32_t start = millis();
  bStatus_t status;
  while ((status = send()) == MSG_BUFFER_NOT_AVAIL || status == blePending || status == bleNoResources) {
    if (bleConnHandle != bleProc.connHandle || millis() - start > bleClientTimeout) {
      break;
    }
    bleStackPollOnce();
  }
  return status;
}

static bool bleUsable(uint16_t connHandle) {
  return bleStackStarted() && !bleStackBusy() && connHandle != BLE_NO_CONNECTION && connHandle == bleConnHandle;
}

static void bleExchangeMtu(void) {
  bleProcStart(PROC_MTU);
  attExchangeMTUReq_t req;
  req.clientRxMTU = bleStackMaxMtu();
  if (bleProcSend([&]() { return GATT_ExchangeMTU(bleConnHandle, &req, bleStackTaskId()); }) == SUCCESS) {
    bleProcWait();
  } else {
    bleProc.kind = PROC_NONE;
  }
}

static BLERemoteCharacteristic *bleFindCharacteristic(uint16_t valueHandle) {
  if (bleDatabase == NULL) {
    return NULL;
  }
  for (unsigned int i = 0; i < bleDatabase->size(); i++) {
    BLERemoteService *s = bleDatabase->get(i);
    for (unsigned int j = 0; j < s->characteristicCount(); j++) {
      if (s->characteristic(j)->valueHandle() == valueHandle) {
        return s->characteristic(j);
      }
    }
  }
  return NULL;
}

static void bleReadData(const uint8_t *data, int length) {
  if (bleProc.valueLength + length > bleProc.bufferSize) {
    int size = bleProc.valueLength + length + 64;
    uint8_t *buffer = (uint8_t *)realloc(bleProc.buffer, size);
    if (buffer == NULL) {
      bleProcFinish(false);
      return;
    }
    bleProc.buffer = buffer;
    bleProc.bufferSize = size;
  }
  memcpy(bleProc.buffer + bleProc.valueLength, data, length);
  bleProc.valueLength += length;
}

static void bleProcMessage(gattMsgEvent_t *msg) {
  uint8_t status = msg->hdr.status;
  bool complete = status == bleProcedureComplete;
  switch (msg->method) {
    case ATT_ERROR_RSP: {
      bleProc.attError = msg->msg.errorRsp.errCode;
      // "not found" ends a discovery; a value that is not long ends a long read
      bool discovery = bleProc.kind == PROC_SERVICES || bleProc.kind == PROC_CHARACTERISTICS ||
                       bleProc.kind == PROC_DESCRIPTORS;
      bool endOfValue = bleProc.kind == PROC_READ && bleProc.valueLength > 0 &&
                        (bleProc.attError == ATT_ERR_ATTR_NOT_LONG || bleProc.attError == ATT_ERR_INVALID_OFFSET);
      bleProcFinish((discovery && bleProc.attError == ATT_ERR_ATTR_NOT_FOUND) || endOfValue);
      break;
    }
    case ATT_EXCHANGE_MTU_RSP:
      if (bleProc.kind == PROC_MTU) {
        bleProcFinish(true);
      }
      break;
    case ATT_READ_BY_GRP_TYPE_RSP:
      if (bleProc.kind == PROC_SERVICES) {
        attReadByGrpTypeRsp_t *rsp = &msg->msg.readByGrpTypeRsp;
        for (uint16_t i = 0; status == SUCCESS && i < rsp->numGrps; i++) {
          const uint8_t *p = rsp->pDataList + i * rsp->len;
          uint16_t startHandle = BUILD_UINT16(p[0], p[1]);
          uint16_t endHandle = BUILD_UINT16(p[2], p[3]);
          BLERemoteService *s = new BLERemoteService(p + 4, rsp->len - 4, bleConnHandle, startHandle, endHandle);
          s->retain();
          bleProc.services->add(s);
        }
        if (complete || status != SUCCESS) {
          bleProcFinish(complete);
        }
      }
      break;
    case ATT_FIND_BY_TYPE_VALUE_RSP:
      if (bleProc.kind == PROC_SERVICES) {
        attFindByTypeValueRsp_t *rsp = &msg->msg.findByTypeValueRsp;
        for (uint16_t i = 0; status == SUCCESS && i < rsp->numInfo; i++) {
          const uint8_t *p = rsp->pHandlesInfo + i * 4;
          BLERemoteService *s = new BLERemoteService(bleProc.service->uuidData(), bleProc.service->uuidLength(),
                                                     bleConnHandle, BUILD_UINT16(p[0], p[1]),
                                                     BUILD_UINT16(p[2], p[3]));
          s->retain();
          bleProc.services->add(s);
        }
        if (complete || status != SUCCESS) {
          bleProcFinish(complete);
        }
      }
      break;
    case ATT_READ_BY_TYPE_RSP:
      if (bleProc.kind == PROC_CHARACTERISTICS) {
        attReadByTypeRsp_t *rsp = &msg->msg.readByTypeRsp;
        for (uint16_t i = 0; status == SUCCESS && i < rsp->numPairs; i++) {
          const uint8_t *p = rsp->pDataList + i * rsp->len;
          uint16_t declarationHandle = BUILD_UINT16(p[0], p[1]);
          uint8_t properties = p[2];
          uint16_t valueHandle = BUILD_UINT16(p[3], p[4]);
          // the characteristic before this one ends before this declaration
          unsigned int count = bleProc.service->characteristicCount();
          if (count > 0) {
            bleProc.service->characteristic(count - 1)->endHandle = declarationHandle - 1;
          }
          BLERemoteCharacteristic *c =
            new BLERemoteCharacteristic(p + 5, rsp->len - 5, bleConnHandle, properties, valueHandle);
          c->endHandle = bleProc.service->endHandle();
          bleProc.service->addCharacteristic(c);
        }
        if (complete || status != SUCCESS) {
          bleProcFinish(complete);
        }
      }
      break;
    case ATT_FIND_INFO_RSP:
      if (bleProc.kind == PROC_DESCRIPTORS) {
        attFindInfoRsp_t *rsp = &msg->msg.findInfoRsp;
        // format 0x01: handles with 16-bit UUIDs, 0x02: with 128-bit UUIDs
        int size = rsp->format == 0x01 ? 4 : 18;
        for (uint16_t i = 0; status == SUCCESS && i < rsp->numInfo; i++) {
          const uint8_t *p = rsp->pInfo + i * size;
          bleProc.characteristic->addDescriptor(
            new BLERemoteDescriptor(p + 2, size - 2, bleConnHandle, BUILD_UINT16(p[0], p[1])));
        }
        if (complete || status != SUCCESS) {
          bleProcFinish(complete);
        }
      }
      break;
    case ATT_READ_RSP:
      if (bleProc.kind == PROC_READ) {
        if (status == SUCCESS) {
          bleReadData(msg->msg.readRsp.pValue, msg->msg.readRsp.len);
        }
        bleProcFinish(status == SUCCESS);
      }
      break;
    case ATT_READ_BLOB_RSP:
      if (bleProc.kind == PROC_READ) {
        if (status == SUCCESS || complete) {
          bleReadData(msg->msg.readBlobRsp.pValue, msg->msg.readBlobRsp.len);
        }
        if (complete || (status != SUCCESS)) {
          bleProcFinish(complete);
        }
      }
      break;
    case ATT_WRITE_RSP:
    case ATT_EXECUTE_WRITE_RSP:
      if (bleProc.kind == PROC_WRITE) {
        bleProcFinish(status == SUCCESS);
      }
      break;
    case ATT_PREPARE_WRITE_RSP:
      if (bleProc.kind == PROC_WRITE && status != SUCCESS) {
        bleProcFinish(false);
      }
      break;
    default:
      break;
  }
}

bool bleCentralGattMessage(gattMsgEvent_t *msg) {
  if (bleConnHandle == BLE_NO_CONNECTION || msg->connHandle != bleConnHandle) {
    return false;
  }
  switch (msg->method) {
    case ATT_MTU_UPDATED_EVENT:
      bleMtu = msg->msg.mtuEvt.MTU;
      return true;
    case ATT_HANDLE_VALUE_NOTI:
    case ATT_HANDLE_VALUE_IND: {
      attHandleValueNoti_t *noti = &msg->msg.handleValueNoti;
      BLERemoteCharacteristic *c = bleFindCharacteristic(noti->handle);
      if (c != NULL) {
        c->valueFromPeripheral(blePeer, noti->pValue, noti->len);
      }
      if (msg->method == ATT_HANDLE_VALUE_IND) {
        ATT_HandleValueCfm(msg->connHandle);
      }
      return true;
    }
    case ATT_HANDLE_VALUE_CFM:
    case ATT_FLOW_CTRL_VIOLATED_EVENT:
      return false;  // the server side's
    default:
      if (bleProc.kind != PROC_NONE && !bleProc.done && msg->connHandle == bleProc.connHandle) {
        bleProcMessage(msg);
      }
      return true;
  }
}

/* discovery */

static bool bleDiscoverServices(BLEPtrList<BLERemoteService *> *services, const char *serviceUuid) {
  bleProcStart(PROC_SERVICES);
  bleProc.services = services;
  bStatus_t status;
  BLERemoteService *wanted = NULL;
  if (serviceUuid == NULL) {
    status = bleProcSend([&]() { return GATT_DiscAllPrimaryServices(bleConnHandle, bleStackTaskId()); });
  } else {
    BLEUuid uuid(serviceUuid);
    if (uuid.length() == 0) {
      bleProc.kind = PROC_NONE;
      return false;
    }
    // a placeholder that carries the UUID for the found services
    wanted = new BLERemoteService(uuid.data(), uuid.length(), bleConnHandle, 0, 0);
    wanted->retain();
    bleProc.service = wanted;
    status = bleProcSend([&]() {
      return GATT_DiscPrimaryServiceByUUID(bleConnHandle, (uint8_t *)uuid.data(), uuid.length(), bleStackTaskId());
    });
  }
  bool ok = status == SUCCESS && bleProcWait();
  if (status != SUCCESS) {
    bleProc.kind = PROC_NONE;
  }
  bleRemoteRelease(wanted);
  return ok;
}

static bool bleDiscoverCharacteristics(BLERemoteService *service) {
  bleProcStart(PROC_CHARACTERISTICS);
  bleProc.service = service;
  bStatus_t status = bleProcSend([&]() {
    return GATT_DiscAllChars(bleConnHandle, service->startHandle(), service->endHandle(), bleStackTaskId());
  });
  if (status != SUCCESS) {
    bleProc.kind = PROC_NONE;
    return false;
  }
  return bleProcWait();
}

static bool bleDiscoverDescriptors(BLERemoteCharacteristic *c) {
  uint16_t first = c->valueHandle() + 1;
  if (first > c->endHandle || first == 0) {
    return true;  // no room for descriptors
  }
  bleProcStart(PROC_DESCRIPTORS);
  bleProc.characteristic = c;
  bStatus_t status = bleProcSend([&]() {
    return GATT_DiscAllCharDescs(bleConnHandle, first, c->endHandle, bleStackTaskId());
  });
  if (status != SUCCESS) {
    bleProc.kind = PROC_NONE;
    return false;
  }
  return bleProcWait();
}

// "180f" <-> "0000180f-0000-1000-8000-00805f9b34fb"; false for other UUIDs
static bool bleOtherUuidForm(const char *uuid, char other[37]) {
  static const uint8_t base[16] = {0xfb, 0x34, 0x9b, 0x5f, 0x80, 0x00, 0x00, 0x80,
                                   0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  BLEUuid u(uuid);
  if (u.length() == 2) {
    uint8_t full[16];
    memcpy(full, base, sizeof(full));
    full[12] = u.data()[0];
    full[13] = u.data()[1];
    BLEUuid::toString(full, sizeof(full), other);
    return true;
  }
  if (u.length() == 16 && memcmp(u.data(), base, 12) == 0 && u.data()[14] == 0 && u.data()[15] == 0) {
    BLEUuid::toString(u.data() + 12, 2, other);
    return true;
  }
  return false;
}

bool bleCentralDiscover(uint16_t connHandle, const char *serviceUuid) {
  if (!bleUsable(connHandle)) {
    return false;
  }
  BLEPtrList<BLERemoteService *> *found = new BLEPtrList<BLERemoteService *>();
  bool ok = bleDiscoverServices(found, serviceUuid);
  // the server compares the UUID's bytes: a 16-bit UUID may be stored in its
  // 128-bit form (or the other way round)
  char other[37];
  if (ok && found->size() == 0 && serviceUuid != NULL && bleOtherUuidForm(serviceUuid, other)) {
    ok = bleDiscoverServices(found, other);
  }
  for (unsigned int i = 0; ok && i < found->size(); i++) {
    BLERemoteService *s = found->get(i);
    ok = bleDiscoverCharacteristics(s);
    for (unsigned int j = 0; ok && j < s->characteristicCount(); j++) {
      ok = bleDiscoverDescriptors(s->characteristic(j));
    }
  }
  if (!ok || connHandle != bleConnHandle) {
    for (unsigned int i = 0; i < found->size(); i++) {
      bleRemoteRelease(found->get(i));
    }
    delete found;
    return false;
  }
  if (serviceUuid == NULL || bleDatabase == NULL) {
    // all services: replace what was found before
    bleDatabaseClear();
    bleDatabase = found;
    return true;
  }
  // one service: add it, unless it's already known
  for (unsigned int i = 0; i < found->size(); i++) {
    BLERemoteService *s = found->get(i);
    bool known = false;
    for (unsigned int j = 0; j < bleDatabase->size(); j++) {
      if (bleDatabase->get(j)->startHandle() == s->startHandle()) {
        known = true;
      }
    }
    if (known) {
      bleRemoteRelease(s);
    } else {
      bleDatabase->add(s);
    }
  }
  delete found;
  return true;
}

unsigned int bleCentralServiceCount(uint16_t connHandle) {
  return (connHandle == bleConnHandle && bleDatabase != NULL) ? bleDatabase->size() : 0;
}

BLERemoteService *bleCentralService(uint16_t connHandle, unsigned int index) {
  return (connHandle == bleConnHandle && bleDatabase != NULL) ? bleDatabase->get(index) : NULL;
}

/* reading and writing (BLEClient.h) */

bool bleClientConnected(uint16_t connHandle) {
  BLE.poll();
  return connHandle != BLE_NO_CONNECTION && connHandle == bleConnHandle;
}

int bleClientMaxValueLength(uint16_t connHandle) {
  (void)connHandle;
  return bleMtu - 3;
}

/* security: pairing when the peripheral asks for it with an ATT error */

// exported by libwchble V1.4, but not in wchble.h
extern "C" uint8_t GAPBondMgr_LinkEst(uint8_t addrType, uint8_t *pDevAddr, uint16_t connHandle, uint8_t role);
extern "C" uint8_t GAPBondMgr_ResolveAddr(uint8_t addrType, uint8_t *pDevAddr, uint8_t *pResolvedAddr);
extern "C" bStatus_t tmos_snv_write(tmosSnvId_t id, tmosSnvLen_t len, void *pBuf);

#define PAIRING_TIMEOUT 30000  // SMP's own timeout; passkey entry takes time

static bool blePairingDone = true;

static bool bleKeySizeValid(const gapBondLTK_t &ltk) {
  return ltk.keySize >= 7 && ltk.keySize <= 16;
}

// After LE Secure Connections pairing, WCH's bond manager (V1.4) stores the LTK
// only as the local LTK, which the peripheral role encrypts with. The central
// role encrypts with the device LTK, which legacy pairing gets from the
// peripheral: without it a central never re-encrypts with the bond. The LTK of
// LE Secure Connections is the same on both sides (EDIV and Rand 0): copy it.
static void bleCompleteScBond(void) {
  uint8_t index = GAPBondMgr_ResolveAddr(blePeer.addressType(), (uint8_t *)blePeer.addressData(), NULL);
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
  if (tmos_snv_read(devLTKNvID(index), sizeof(device), &device) == SUCCESS && bleKeySizeValid(device)) {
    return;
  }
  tmos_snv_write(devLTKNvID(index), sizeof(local), &local);
  GAPBondMgr_SetParameter(GAPBOND_BOND_UPDATE, 0, NULL);  // to flash
}

void bleCentralPairState(uint16_t connHandle, uint8_t state, uint8_t status) {
  if (connHandle != bleConnHandle) {
    return;
  }
  if (state == GAPBOND_PAIRING_STATE_COMPLETE || state == GAPBOND_PAIRING_STATE_BONDED) {
    blePairingDone = true;
  }
  if (state == GAPBOND_PAIRING_STATE_BOND_SAVED && status == SUCCESS) {
    bleCompleteScBond();
  }
}

static bool bleSecurityError(uint8_t attError) {
  return attError == ATT_ERR_INSUFFICIENT_AUTHEN || attError == ATT_ERR_INSUFFICIENT_ENCRYPT ||
         attError == ATT_ERR_INSUFFICIENT_KEY_SIZE;
}

// encrypts the connection: with the keys of a bond, else by pairing. True if it
// became encrypted. An encrypted connection that still isn't enough (no MITM)
// isn't paired again.
static bool bleSecure(void) {
  uint16_t connHandle = bleConnHandle;
  // also when not pairable: with a bond this encrypts the link, a new
  // pairing is refused in the pair state callback
  if (linkDB_State(connHandle, LINK_ENCRYPTED)) {
    return false;
  }
  blePairingDone = false;
  uint8_t mode = GAPBOND_PAIRING_MODE_INITIATE;
  GAPBondMgr_SetParameter(GAPBOND_CENT_PAIRING_MODE, sizeof(mode), &mode);
  GAPBondMgr_LinkEst(blePeer.addressType(), (uint8_t *)blePeer.addressData(), connHandle, GAP_PROFILE_CENTRAL);
  bleStackApplyBondParameters();
  uint32_t start = millis();
  while (!blePairingDone && bleConnHandle == connHandle && millis() - start < PAIRING_TIMEOUT) {
    bleStackPollOnce();
  }
  return bleConnHandle == connHandle && linkDB_State(connHandle, LINK_ENCRYPTED);
}

static bool bleReadOnce(uint16_t connHandle, uint16_t handle, BLERemoteValue &value) {
  if (!bleUsable(connHandle)) {
    return false;
  }
  bleProcStart(PROC_READ);
  attReadReq_t req;
  req.handle = handle;
  bStatus_t status = bleProcSend([&]() { return GATT_ReadCharValue(bleConnHandle, &req, bleStackTaskId()); });
  bool ok = status == SUCCESS && bleProcWait();
  // a full packet: the value may be longer, read the rest with Read Blob
  if (ok && bleProc.valueLength == bleMtu - 1) {
    int length = bleProc.valueLength;
    uint8_t *buffer = bleProc.buffer;
    int bufferSize = bleProc.bufferSize;
    bleProcStart(PROC_READ);
    bleProc.buffer = buffer;
    bleProc.bufferSize = bufferSize;
    bleProc.valueLength = length;
    attReadBlobReq_t blob;
    blob.handle = handle;
    blob.offset = length;
    status = bleProcSend([&]() { return GATT_ReadLongCharValue(bleConnHandle, &blob, bleStackTaskId()); });
    ok = status == SUCCESS && bleProcWait();
    // a value of exactly one packet: the server says it's not long
    if (!ok && bleProc.valueLength == length) {
      ok = bleProc.attError == ATT_ERR_ATTR_NOT_LONG || bleProc.attError == ATT_ERR_INVALID_OFFSET;
    }
  }
  if (status != SUCCESS) {
    bleProc.kind = PROC_NONE;
  }
  if (ok) {
    ok = value.set(bleProc.buffer, bleProc.valueLength);
  }
  free(bleProc.buffer);
  bleProc.buffer = NULL;
  return ok;
}

bool bleClientRead(uint16_t connHandle, uint16_t handle, BLERemoteValue &value) {
  if (bleReadOnce(connHandle, handle, value)) {
    return true;
  }
  return bleSecurityError(bleProc.attError) && bleSecure() && bleReadOnce(connHandle, handle, value);
}

static bool bleWriteOnce(uint16_t connHandle, uint16_t handle, const uint8_t *value, int length, bool withResponse) {
  if (!bleUsable(connHandle) || length < 0 || length > 512) {
    return false;
  }
  bleProcStart(PROC_WRITE);
  bStatus_t status;
  if (!withResponse || length <= bleMtu - 3) {
    attWriteReq_t req;
    req.handle = handle;
    req.len = length;
    req.sig = FALSE;
    req.cmd = withResponse ? FALSE : TRUE;
    status = bleProcSend([&]() {
      req.pValue = (uint8_t *)GATT_bm_alloc(bleConnHandle, ATT_WRITE_REQ, length, NULL, 0);
      if (req.pValue == NULL) {
        return (bStatus_t)bleNoResources;
      }
      memcpy(req.pValue, value, length);
      bStatus_t s = withResponse ? GATT_WriteCharValue(bleConnHandle, &req, bleStackTaskId())
                                 : GATT_WriteNoRsp(bleConnHandle, &req);
      if (s != SUCCESS) {
        GATT_bm_free((gattMsg_t *)&req, ATT_WRITE_REQ);
      }
      return s;
    });
    if (!withResponse) {
      bleProc.kind = PROC_NONE;
      return status == SUCCESS;
    }
  } else {
    // longer than a packet: Prepare Write Requests and an Execute Write Request
    attPrepareWriteReq_t req;
    req.handle = handle;
    req.offset = 0;
    req.len = length;
    status = bleProcSend([&]() {
      req.pValue = (uint8_t *)GATT_bm_alloc(bleConnHandle, ATT_PREPARE_WRITE_REQ, length, NULL, 0);
      if (req.pValue == NULL) {
        return (bStatus_t)bleNoResources;
      }
      memcpy(req.pValue, value, length);
      bStatus_t s = GATT_WriteLongCharValue(bleConnHandle, &req, bleStackTaskId());
      if (s != SUCCESS) {
        GATT_bm_free((gattMsg_t *)&req, ATT_PREPARE_WRITE_REQ);
      }
      return s;
    });
  }
  if (status != SUCCESS) {
    bleProc.kind = PROC_NONE;
    return false;
  }
  return bleProcWait();
}

bool bleClientWrite(uint16_t connHandle, uint16_t handle, const uint8_t *value, int length, bool withResponse) {
  if (bleWriteOnce(connHandle, handle, value, length, withResponse)) {
    return true;
  }
  return withResponse && bleSecurityError(bleProc.attError) && bleSecure() &&
         bleWriteOnce(connHandle, handle, value, length, withResponse);
}

/* the stack (BLEStackWch.h) */

void bleCentralInit(void) {
  GATT_InitClient();
  GATT_RegisterForInd(bleStackTaskId());
}

bool bleCentralReady(void) {
  return bleCentralStarted;
}

void bleCentralStartDevice(void) {
  GAPRole_CentralStartDevice(bleStackTaskId(), bleStackBondCallbacks(), &bleCentralCallbacks);
}

int bleCentralRssi(uint16_t connHandle) {
  if (connHandle != bleConnHandle) {
    return 127;
  }
  // ask the controller, unless this runs inside the stack
  if (!bleStackBusy() && GAPRole_ReadRssiCmd(connHandle) == SUCCESS) {
    bleRssiPending = true;
    uint32_t start = millis();
    while (bleRssiPending && bleConnHandle == connHandle && millis() - start < 100) {
      bleStackPollOnce();
    }
  }
  return bleRssi;
}

uint16_t bleCentralConnection(void) {
  return bleConnHandle;
}

bool bleCentralPeerIs(const uint8_t address[6]) {
  return bleConnHandle != BLE_NO_CONNECTION && bleSameAddress(blePeer.addressData(), address);
}

bool bleCentralConnect(const BLEDevice &peripheral) {
  if (!bleStackBegin() || !bleCentralStarted || bleStackBusy()) {
    return false;
  }
  if (bleConnHandle != BLE_NO_CONNECTION) {
    // one connection to a peripheral
    return bleSameAddress(blePeer.addressData(), peripheral.addressData());
  }
  // the controller can't scan and initiate at once
  bool wasScanning = bleScanWanted;
  bleScanWanted = false;
  bleScanHalt();

  uint16_t intervalMin = CONN_INTERVAL_MIN, intervalMax = CONN_INTERVAL_MAX;
  uint16_t timeout = CONN_SUPERVISION_TIMEOUT;
  bleStackConnectionInterval(&intervalMin, &intervalMax, &timeout);
  GAP_SetParamValue(TGAP_CONN_EST_INT_MIN, intervalMin);
  GAP_SetParamValue(TGAP_CONN_EST_INT_MAX, intervalMax);
  GAP_SetParamValue(TGAP_CONN_EST_SUPERV_TIMEOUT, timeout);

  blePeer = peripheral;
  bleConnecting = true;
  bleConnectStatus = SUCCESS;
  if (GAPRole_CentralEstablishLink(FALSE, FALSE, peripheral.addressType(), (uint8_t *)peripheral.addressData()) !=
      SUCCESS) {
    bleConnecting = false;
  }
  uint32_t start = millis();
  while (bleConnecting && millis() - start < bleClientTimeout) {
    bleStackPollOnce();
  }
  if (bleConnecting) {
    // not found: cancel the connection attempt
    GAPRole_TerminateLink(GAP_CONNHANDLE_INIT);
    start = millis();
    while (bleConnecting && millis() - start < 500) {
      bleStackPollOnce();
    }
    bleConnecting = false;
  }
  if (bleConnHandle == BLE_NO_CONNECTION) {
    if (wasScanning) {
      bleScanWanted = true;
      bleScanStart();
    }
    return false;
  }
  // larger packets, if the peripheral can do them
  bleExchangeMtu();
  return bleConnHandle != BLE_NO_CONNECTION;
}

/* BLELocalDevice: scanning */

int BLELocalDevice::scan(bool withDuplicates) {
  return bleScanBegin(FILTER_NONE, String(""), withDuplicates);
}

int BLELocalDevice::scanForName(String name, bool withDuplicates) {
  return bleScanBegin(FILTER_NAME, name, withDuplicates);
}

int BLELocalDevice::scanForUuid(String uuid, bool withDuplicates) {
  return bleScanBegin(FILTER_UUID, uuid, withDuplicates);
}

int BLELocalDevice::scanForAddress(String address, bool withDuplicates) {
  // "aa:bb:cc:dd:ee:ff", most significant byte first
  uint8_t parsed[B_ADDR_LEN];
  int nibbles = 0;
  for (unsigned int i = 0; i < address.length() && nibbles < 12; i++) {
    char ch = address[i];
    int v = (ch >= '0' && ch <= '9') ? ch - '0'
            : (ch >= 'a' && ch <= 'f') ? ch - 'a' + 10
            : (ch >= 'A' && ch <= 'F') ? ch - 'A' + 10
                                       : -1;
    if (v < 0) {
      continue;
    }
    int byte = 5 - nibbles / 2;
    parsed[byte] = (nibbles & 1) ? (parsed[byte] | v) : (v << 4);
    nibbles++;
  }
  if (nibbles != 12) {
    return 0;
  }
  memcpy(bleScanFilterAddress, parsed, B_ADDR_LEN);
  return bleScanBegin(FILTER_ADDRESS, address, withDuplicates);
}

void BLELocalDevice::stopScan() {
  bleScanWanted = false;
  if (bleStackStarted()) {
    bleScanHalt();
  }
}

BLEDevice BLELocalDevice::available() {
  poll();
  if (bleAvailableCount == 0) {
    return BLEDevice();
  }
  BLEDevice device = bleAvailable[bleAvailableHead];
  bleAvailableHead = (bleAvailableHead + 1) % AVAILABLE_NUM;
  bleAvailableCount--;
  return device;
}

void BLELocalDevice::setTimeout(unsigned long timeout) {
  bleClientTimeout = timeout;
}

#endif  // CH32V20x_D8W
