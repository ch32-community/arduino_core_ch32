/*
  ArduinoBLE on WCH's BLE stack: HCIClass

  ArduinoBLE's HCIClass sends HCI commands to a Bluetooth controller and
  dispatches its events. WCH's stack has no HCI: this HCIClass does the same
  with the stack's GAPRole peripheral and central roles.

  - advertising and scanning (GAP.cpp's HCI commands): GAPRole parameters,
    GAPRole_CentralStartDiscovery()
  - connections: GAPRole_CentralEstablishLink(), GAPRole_TerminateLink(); the
    roles' link events become ATT.addConnection()/removeConnection() and
    L2CAPSignaling.addConnection()/removeConnection(), like HCI's LE Connection
    Complete and Disconnection Complete events
  - poll(): runs the stack, then dispatches what its callbacks queued
    (advertising reports to GAP, connections), so that the sketch's handlers
    run outside the stack, as with ArduinoBLE's HCI
*/

#include "utility/wch/BLEChipWch.h"

#if defined(ARDUINOBLE_WCH)

#include "utility/wch/BLEStackWch.h"

#include "utility/ATT.h"
#include "utility/GAP.h"
#include "utility/HCI.h"
#include "utility/L2CAPSignaling.h"

// HCI's role in the LE Connection Complete event, as ATTClass expects it
#define HCI_ROLE_CENTRAL    0x00
#define HCI_ROLE_PERIPHERAL 0x01

// connections at a time: one in each role (BLEStackWch.cpp)
#define CONN_NUM 2
// what the stack's callbacks hand to poll()
#define QUEUE_NUM 8
#define ADV_DATA_MAX 31

/* state */

static bool blePeripheralStarted = false;
static bool bleCentralStarted = false;

static bool bleScanWanted = false;  // ArduinoBLE's scan (BLE.scan())
static uint8_t bleScanUsers = 0;    // BLE5 (BLEWch): HCI_SCAN_USER_*
static uint8_t bleScanUserPhys[2] = {0, 0};  // of HCI_SCAN_USER_EXTENDED, HCI_SCAN_USER_SYNC
static bool bleScanRunning = false;
static bool bleScanHalting = false;  // bleScanHalt() waits: don't scan again by itself
static bool bleScanActive = true;
static bool bleScanFilterDuplicates = true;
static uint16_t bleScanInterval = 16;
static uint16_t bleScanWindow = 16;

// the settings of the running scan
static struct {
  uint8_t phys;
  bool active;
  bool filterDuplicates;
  uint16_t interval;
  uint16_t window;
} bleScanSettings;

static bool bleHciBegun = false;  // between BLE.begin() and BLE.end()
static bool bleConnecting = false;

// Only the peer's first packet proves a connection: when the peripheral misses the
// connection request, the link ends after six intervals with this reason (Core
// Specification), and a central is meant to try again. A CH582 as central loses
// about one of six connections this way. leCreateConn()'s connection is reported
// when that time has passed, and tried again until then.
#define REASON_NOT_ESTABLISHED 0x3E
#define CONNECT_RETRIES 3
static struct {
  uint8_t addressType;
  uint8_t address[B_ADDR_LEN];
  uint8_t retries;  // left
  bool again;       // try again in poll()
} bleConnect;

// BLE5 (BLEWch): extended advertising instead of ArduinoBLE's, and the
// handler of the extended advertising reports and periodic sync events
static bool bleExtAdvertising = false;
// BLE.advertise() in a characteristic handler, with services that the stack
// can't register while it runs: advertising starts after they are registered
static bool bleAdvertiseAfterSync = false;
static void (*bleBle5Event)(gapRoleEvent_t *event) = NULL;
static void (*bleBle5Poll)(void) = NULL;

static bool bleScanNeeded(void) {
  return bleScanWanted || bleScanUsers != 0;
}

// the PHYs all of the scan's users need
static uint8_t bleScanPhys(void) {
  uint8_t phys = bleScanWanted ? GAP_PHY_BIT_LE_1M : 0;
  if (bleScanUsers & HCI_SCAN_USER_EXTENDED) {
    phys |= bleScanUserPhys[0];
  }
  if (bleScanUsers & HCI_SCAN_USER_SYNC) {
    phys |= bleScanUserPhys[1];
  }
  return phys != 0 ? phys : GAP_PHY_BIT_LE_1M;
}

static struct {
  uint16_t handle;
  bool central;  // our role
  bool encrypted;
  bool closing;    // disconnect() was called
} bleConnections[CONN_NUM] = {{BLE_WCH_NO_CONNECTION, false, false, false},
                              {BLE_WCH_NO_CONNECTION, false, false, false}};

static volatile bool bleRssiPending = false;
static uint16_t bleRssiHandle = BLE_WCH_NO_CONNECTION;
static int8_t bleRssi = 127;

enum { EVENT_ADVERTISING_REPORT, EVENT_LINK_UP, EVENT_LINK_DOWN };

struct BLEHciEvent {
  uint8_t kind;
  uint8_t type;  // report: the advertisement type; link up: HCI's role
  uint8_t addressType;
  uint8_t address[B_ADDR_LEN];
  int8_t rssi;
  uint8_t length;
  uint8_t clockAccuracy;
  uint16_t handle;
  uint16_t interval;
  uint16_t latency;
  uint16_t supervisionTimeout;  // link down: the reason
  uint32_t time;                // link up: millis()
  uint8_t data[ADV_DATA_MAX];
};

static BLEHciEvent bleQueue[QUEUE_NUM];
static uint8_t bleQueueHead = 0;
static uint8_t bleQueueCount = 0;

static void bleQueueRemove(uint8_t i) {
  for (; i + 1 < bleQueueCount; i++) {
    bleQueue[(bleQueueHead + i) % QUEUE_NUM] = bleQueue[(bleQueueHead + i + 1) % QUEUE_NUM];
  }
  bleQueueCount--;
}

// makes room for a connection event: without the oldest advertising report
static bool bleQueueDropReport(void) {
  for (uint8_t i = 0; i < bleQueueCount; i++) {
    if (bleQueue[(bleQueueHead + i) % QUEUE_NUM].kind == EVENT_ADVERTISING_REPORT) {
      bleQueueRemove(i);
      return true;
    }
  }
  return false;
}

// A scan response reaches GAP only right after an advertisement of the same
// device: GAP.cpp (ArduinoBLE's) appends it to the advertising data of the
// device, in a buffer for one of each. Without the advertisement (dropped by a
// full queue) a second response would overrun it. The stack reports the
// response right after the advertisement, a few entries suffice; a device that
// isn't in them has its response dropped. Only a scannable advertisement
// (ADV_IND, ADV_SCAN_IND) allows a response: GAP always replaces the stored data
// for these, while a non-connectable one can go to a discover handler and leave
// it as it is.
#define BLE_REPORT_PEERS 8
static struct {
  uint8_t address[B_ADDR_LEN];
  uint8_t addressType;
  bool advertised;  // the last report that reached GAP was a scannable advertisement
} bleReportPeers[BLE_REPORT_PEERS];
static uint8_t bleReportPeerNext = 0;

static bool bleReportPass(uint8_t type, uint8_t addressType, const uint8_t address[B_ADDR_LEN]) {
  int found = -1;
  for (int i = 0; i < BLE_REPORT_PEERS; i++) {
    if (bleReportPeers[i].addressType == addressType &&
        memcmp(bleReportPeers[i].address, address, B_ADDR_LEN) == 0) {
      found = i;
      break;
    }
  }
  if (type == 0x04) {  // SCAN_RSP
    if (found < 0 || !bleReportPeers[found].advertised) {
      return false;
    }
    bleReportPeers[found].advertised = false;
    return true;
  }
  bool scannable = type == 0x00 || type == 0x02;  // ADV_IND, ADV_SCAN_IND
  if (found < 0) {
    if (!scannable) {
      return true;
    }
    found = bleReportPeerNext;
    bleReportPeerNext = (bleReportPeerNext + 1) % BLE_REPORT_PEERS;
    bleReportPeers[found].addressType = addressType;
    memcpy(bleReportPeers[found].address, address, B_ADDR_LEN);
  }
  bleReportPeers[found].advertised = scannable;
  return true;
}

// all advertising reports; link events stay for poll()
static void bleQueueDropReports(void) {
  for (uint8_t i = 0; i < bleQueueCount;) {
    if (bleQueue[(bleQueueHead + i) % QUEUE_NUM].kind == EVENT_ADVERTISING_REPORT) {
      bleQueueRemove(i);
    } else {
      i++;
    }
  }
}

// takes the link up event of a connection as central out of the queue; false if it
// was reported already. BLE_WCH_NO_CONNECTION: of any.
static bool bleQueueTakeLinkUp(uint16_t *handle) {
  for (uint8_t i = 0; i < bleQueueCount; i++) {
    BLEHciEvent *event = &bleQueue[(bleQueueHead + i) % QUEUE_NUM];
    if (event->kind == EVENT_LINK_UP && event->type == HCI_ROLE_CENTRAL &&
        (*handle == BLE_WCH_NO_CONNECTION || event->handle == *handle)) {
      *handle = event->handle;
      bleQueueRemove(i);
      return true;
    }
  }
  return false;
}

// a new connection as central that may still turn out not to be established
static bool bleQueueHeld(const BLEHciEvent *event) {
  return event->kind == EVENT_LINK_UP && event->type == HCI_ROLE_CENTRAL &&
         millis() - event->time < event->interval * 7u * 5 / 4 + 5;  // 1.25 ms
}

// makes room for a link event: without a connection that came up and went down
// again since the last poll(), which ATT never saw. The queue then holds at most
// a link down for each connection that ATT knows and a link up for each one
// that is up: four.
static bool bleQueueDropLinkPair(void) {
  for (uint8_t i = 0; i < bleQueueCount; i++) {
    const BLEHciEvent *up = &bleQueue[(bleQueueHead + i) % QUEUE_NUM];
    if (up->kind != EVENT_LINK_UP) {
      continue;
    }
    for (uint8_t j = i + 1; j < bleQueueCount; j++) {
      const BLEHciEvent *down = &bleQueue[(bleQueueHead + j) % QUEUE_NUM];
      if (down->kind == EVENT_LINK_DOWN && down->handle == up->handle) {
        bleQueueRemove(j);
        bleQueueRemove(i);
        return true;
      }
    }
  }
  return false;
}

static BLEHciEvent *bleQueueAdd(uint8_t kind) {
  // advertising reports keep room for the connection events, which must not get
  // lost
  if (kind == EVENT_ADVERTISING_REPORT ? bleQueueCount >= QUEUE_NUM - 2
                                       : bleQueueCount >= QUEUE_NUM && !bleQueueDropReport() &&
                                           !bleQueueDropLinkPair()) {
    return NULL;
  }
  BLEHciEvent *event = &bleQueue[(bleQueueHead + bleQueueCount) % QUEUE_NUM];
  bleQueueCount++;
  memset(event, 0, sizeof(*event));
  event->kind = kind;
  return event;
}

/* connections */

static int bleConnectionIndex(uint16_t handle) {
  for (int i = 0; i < CONN_NUM; i++) {
    if (bleConnections[i].handle == handle) {
      return i;
    }
  }
  return -1;
}

// Advertising stops asynchronously: an enable while the stack is still ending
// the last advertising is lost (the role stays in GAPROLE_WAITING). A disable
// waits for the stop, unless it comes from within the stack's task loop.
static bool bleSetAdvertising(bool enable) {
  uint8_t value = enable ? TRUE : FALSE;
  if (GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(value), &value) != SUCCESS) {
    return false;
  }
  if (!enable && !bleStackBusy()) {
    uint32_t start = millis();
    gapRole_States_t state = GAPROLE_ADVERTISING;  // other bits: periodic advertising
    while (GAPRole_GetParameter(GAPROLE_STATE, &state) == SUCCESS &&
           (state & GAPROLE_STATE_ADV_MASK) == GAPROLE_ADVERTISING && millis() - start < 200) {
      bleStackProcess();
    }
  }
  return true;
}

static void bleScanHalt(void) {
  if (!bleScanRunning) {
    return;
  }
  GAPRole_CentralCancelDiscovery();
  if (bleStackBusy()) {
    return;  // no waiting here: GAP_DEVICE_DISCOVERY_EVENT follows, and scans again if needed
  }
  // the discovery ends with GAP_DEVICE_DISCOVERY_EVENT
  bleScanHalting = true;
  uint32_t start = millis();
  while (bleScanRunning && millis() - start < 500) {
    bleStackProcess();
  }
  bleScanHalting = false;
  bleScanRunning = false;
}

// scans with the current settings: a running scan with others starts again
static bool bleScanStart(void) {
  uint8_t phys = bleScanPhys();
  if (bleScanRunning) {
    if (bleScanSettings.phys == phys && bleScanSettings.active == bleScanActive &&
        bleScanSettings.filterDuplicates == bleScanFilterDuplicates &&
        bleScanSettings.interval == bleScanInterval && bleScanSettings.window == bleScanWindow) {
      return true;
    }
    bleScanHalt();
    if (bleScanRunning) {
      return true;  // inside the stack: it starts again when this scan has ended
    }
  }
  GAP_SetParamValue(TGAP_DISC_SCAN, 0);  // no timeout
  GAP_SetParamValue(TGAP_DISC_SCAN_INT, bleScanInterval);
  GAP_SetParamValue(TGAP_DISC_SCAN_WIND, bleScanWindow);
  GAP_SetParamValue(TGAP_FILTER_ADV_REPORTS, bleScanFilterDuplicates ? TRUE : FALSE);
  GAP_SetParamValue(TGAP_DISC_SCAN_PHY, phys);
  if (GAPRole_CentralStartDiscovery(DEVDISC_MODE_ALL, bleScanActive ? TRUE : FALSE, FALSE) != SUCCESS) {
    return false;
  }
  bleScanSettings.phys = phys;
  bleScanSettings.active = bleScanActive;
  bleScanSettings.filterDuplicates = bleScanFilterDuplicates;
  bleScanSettings.interval = bleScanInterval;
  bleScanSettings.window = bleScanWindow;
  bleScanRunning = true;
  return true;
}

static void bleLinkEstablished(gapEstLinkReqEvent_t *event) {
  bool central = event->connRole == GAP_PROFILE_CENTRAL;
  if (central || event->hdr.status != SUCCESS) {
    bleConnecting = false;  // the end of leCreateConn()'s attempt
  }
  if (event->hdr.status != SUCCESS || bleConnectionIndex(event->connectionHandle) >= 0) {
    return;  // a cancelled connection attempt, or the other role's callback
  }
  if (!bleHciBegun) {
    GAPRole_TerminateLink(event->connectionHandle);  // an attempt that outlived BLE.end()
    return;
  }
  int index = bleConnectionIndex(BLE_WCH_NO_CONNECTION);
  if (index < 0) {
    GAPRole_TerminateLink(event->connectionHandle);
    return;
  }
  if (!central) {
    // with room for two peripheral connections the stack would go on
    // advertising: a controller stops when a central connects
    bleSetAdvertising(false);
  }
  bleConnections[index].handle = event->connectionHandle;
  bleConnections[index].central = central;
  bleConnections[index].encrypted = false;
  bleConnections[index].closing = false;
  bleAttConnectionUp(event->connectionHandle);

  BLEHciEvent *queued = bleQueueAdd(EVENT_LINK_UP);
  if (queued == NULL) {
    GAPRole_TerminateLink(event->connectionHandle);
    return;
  }
  queued->type = central ? HCI_ROLE_CENTRAL : HCI_ROLE_PERIPHERAL;
  queued->handle = event->connectionHandle;
  queued->addressType = event->devAddrType;
  memcpy(queued->address, event->devAddr, B_ADDR_LEN);
  queued->interval = event->connInterval;
  queued->latency = event->connLatency;
  queued->supervisionTimeout = event->connTimeout;
  queued->clockAccuracy = event->clockAccuracy;
  queued->time = millis();
}

static void bleLinkTerminated(gapTerminateLinkEvent_t *event) {
  int index = bleConnectionIndex(event->connectionHandle);
  if (index < 0) {
    return;  // the other role's callback
  }
  bleConnections[index].handle = BLE_WCH_NO_CONNECTION;
  bleConnections[index].encrypted = false;
  bleAttConnectionDown(event->connectionHandle);

  uint16_t handle = event->connectionHandle;
  if (event->reason == REASON_NOT_ESTABLISHED && bleConnect.retries > 0 && !bleConnecting &&
      bleQueueTakeLinkUp(&handle)) {
    bleConnect.retries--;
    bleConnect.again = true;
    bleConnecting = true;  // no scan in between
    return;
  }

  BLEHciEvent *queued = bleQueueAdd(EVENT_LINK_DOWN);
  if (queued != NULL) {
    queued->handle = event->connectionHandle;
    queued->supervisionTimeout = event->reason;
  }
}

static void bleAdvertisingReport(gapDeviceInfoEvent_t *info) {
  if (!bleScanWanted) {
    return;
  }
  BLEHciEvent *queued = bleQueueAdd(EVENT_ADVERTISING_REPORT);
  if (queued == NULL) {
    return;  // dropped, like a controller with full buffers
  }
  // the report types of WCH's GAP (GAP_ADRPT_*) are HCI's
  queued->type = info->eventType;
  queued->addressType = info->addrType;
  memcpy(queued->address, info->addr, B_ADDR_LEN);
  queued->rssi = info->rssi;
  queued->length = info->dataLen > ADV_DATA_MAX ? ADV_DATA_MAX : info->dataLen;
  memcpy(queued->data, info->pEvtData, queued->length);
}

// An extended advertising report, for ArduinoBLE's scan too (BLE.scan() then
// finds BLE5 advertisers): as the legacy report of the same kind, if the data
// fits into one
// the stack's extended report type (bits 0-4: GAP_ADRPT_*, a number) as HCI's
// event type bits (GAP_ADRPT_ADV_CONNECTABLE ...)
#define BLE_ADRPT_ADV_LEGACY (1 << 4)  // HCI's, which the stack's header lacks
uint8_t bleHciExtReportFlags(uint8_t eventType) {
  static const uint8_t flags[] = {
    BLE_ADRPT_ADV_LEGACY | GAP_ADRPT_ADV_CONNECTABLE | GAP_ADRPT_ADV_SCANNABLE,  // ADV_IND
    BLE_ADRPT_ADV_LEGACY | GAP_ADRPT_ADV_CONNECTABLE | GAP_ADRPT_ADV_DITECTED,   // ADV_DIRECT_IND
    BLE_ADRPT_ADV_LEGACY | GAP_ADRPT_ADV_SCANNABLE,                              // ADV_SCAN_IND
    BLE_ADRPT_ADV_LEGACY,                                                        // ADV_NONCONN_IND
    BLE_ADRPT_ADV_LEGACY | GAP_ADRPT_ADV_SCANNABLE | GAP_ADRPT_SCAN_RESPONSE,    // SCAN_RSP
    GAP_ADRPT_ADV_CONNECTABLE | GAP_ADRPT_ADV_DITECTED,                          // EXT_CONN_DIRECT
    GAP_ADRPT_ADV_SCANNABLE,                                                     // EXT_SCAN_UNDIRECT
    0,                                                                           // EXT_NONCONN_NONSCAN_UNDIRECT
    GAP_ADRPT_ADV_CONNECTABLE,                                                   // EXT_CONN_UNDIRECT
    GAP_ADRPT_ADV_SCANNABLE | GAP_ADRPT_ADV_DITECTED,                            // EXT_SCAN_DIRECT
    GAP_ADRPT_ADV_DITECTED,                                                      // EXT_NONCONN_NONSCAN_DIRECT
    GAP_ADRPT_ADV_SCANNABLE | GAP_ADRPT_SCAN_RESPONSE,                           // EXT_SCAN_RESPONSE
  };
  uint8_t type = eventType & ~GAP_ADRPT_EXT_DATA_MASK;
  return type < sizeof(flags) ? flags[type] : 0;
}

static void bleExtAdvertisingReport(gapExtAdvDeviceInfoEvent_t *info) {
  if (!bleScanWanted || info->dataLen > ADV_DATA_MAX ||
      (info->eventType & GAP_ADRPT_EXT_DATA_MASK) != GAP_ADRPT_EXT_DATA_COMPLETE) {
    return;
  }
  // as legacy reports, for ArduinoBLE's GAP
  uint8_t flags = bleHciExtReportFlags(info->eventType);
  uint8_t type;
  if (flags & GAP_ADRPT_SCAN_RESPONSE) {
    type = GAP_ADRPT_SCAN_RSP;
  } else if (flags & GAP_ADRPT_ADV_CONNECTABLE) {
    type = GAP_ADRPT_ADV_IND;
  } else if (flags & GAP_ADRPT_ADV_SCANNABLE) {
    type = GAP_ADRPT_ADV_SCAN_IND;
  } else {
    type = GAP_ADRPT_ADV_NONCONN_IND;
  }
  BLEHciEvent *queued = bleQueueAdd(EVENT_ADVERTISING_REPORT);
  if (queued == NULL) {
    return;
  }
  queued->type = type;
  queued->addressType = info->addrType;
  memcpy(queued->address, info->addr, B_ADDR_LEN);
  queued->rssi = info->rssi;
  queued->length = info->dataLen;
  memcpy(queued->data, info->pEvtData, info->dataLen);
  // ArduinoBLE lists an ADV_IND's device after its scan response, which
  // connectable extended advertising (never scannable) doesn't have: an empty one
  if (type == GAP_ADRPT_ADV_IND && !(flags & GAP_ADRPT_ADV_SCANNABLE)) {
    queued = bleQueueAdd(EVENT_ADVERTISING_REPORT);
    if (queued != NULL) {
      queued->type = GAP_ADRPT_SCAN_RSP;
      queued->addressType = info->addrType;
      memcpy(queued->address, info->addr, B_ADDR_LEN);
      queued->rssi = info->rssi;
      queued->length = 0;
    }
  }
}

/* the roles' callbacks */

static void blePeripheralStateChange(gapRole_States_t newState, gapRoleEvent_t *pEvent) {
  switch (newState & GAPROLE_STATE_ADV_MASK) {
    case GAPROLE_STARTED:
      blePeripheralStarted = true;
      break;
    case GAPROLE_ADVERTISING:
    case GAPROLE_WAITING:
      if (pEvent->gap.opcode == GAP_LINK_TERMINATED_EVENT) {
        bleLinkTerminated(&pEvent->linkTerminate);
      }
      break;
    case GAPROLE_CONNECTED:
    case GAPROLE_CONNECTED_ADV:
      if (pEvent->gap.opcode == GAP_LINK_ESTABLISHED_EVENT) {
        bleLinkEstablished(&pEvent->linkCmpl);
      }
      break;
    default:
      break;
  }
}

static void bleRssiRead(uint16_t connHandle, int8_t rssi) {
  if (connHandle == bleRssiHandle) {
    bleRssi = rssi;
    bleRssiPending = false;
  }
}

static void blePeripheralParamUpdate(uint16_t connHandle, uint16_t connInterval, uint16_t connSlaveLatency,
                                     uint16_t connTimeout) {
  (void)connHandle;
  (void)connInterval;
  (void)connSlaveLatency;
  (void)connTimeout;
}

static gapRolesCBs_t blePeripheralCallbacks = {
  blePeripheralStateChange,
  bleRssiRead,
  blePeripheralParamUpdate,
};

static void bleCentralEvent(gapRoleEvent_t *event) {
  switch (event->gap.opcode) {
    case GAP_DEVICE_INIT_DONE_EVENT:
      bleCentralStarted = true;
      break;
    case GAP_DEVICE_INFO_EVENT:
      bleAdvertisingReport(&event->deviceInfo);
      if (bleBle5Event != NULL) {
        bleBle5Event(event);
      }
      break;
    case GAP_DEVICE_DISCOVERY_EVENT:
      bleScanRunning = false;
      // the discovery ended by itself: go on scanning, unless a connection is made
      if (bleScanNeeded() && !bleConnecting && !bleScanHalting) {
        bleScanStart();
      }
      break;
    case GAP_EXT_ADV_DEVICE_INFO_EVENT:
      bleExtAdvertisingReport(&event->deviceExtAdvInfo);
      if (bleBle5Event != NULL) {
        bleBle5Event(event);
      }
      break;
    case GAP_SYNC_ESTABLISHED_EVENT:
    case GAP_PERIODIC_ADV_DEVICE_INFO_EVENT:
    case GAP_SYNC_LOST_EVENT:
      if (bleBle5Event != NULL) {
        bleBle5Event(event);
      }
      break;
    case GAP_LINK_ESTABLISHED_EVENT:
      bleLinkEstablished(&event->linkCmpl);
      break;
    case GAP_LINK_TERMINATED_EVENT:
      bleLinkTerminated(&event->linkTerminate);
      break;
    default:
      break;
  }
}

static gapCentralRoleCB_t bleCentralCallbacks = {
  bleRssiRead,
  bleCentralEvent,
  NULL,
};

void bleHciStartDevice(void) {
  // as an HCI controller: no advertising before the sketch asks (the role's
  // default is to advertise right away)
  uint8_t advertise = FALSE;
  GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(advertise), &advertise);
  GAPRole_PeripheralStartDevice(bleStackTaskId(), bleStackBondCallbacks(), &blePeripheralCallbacks);
  GAPRole_CentralStartDevice(bleStackTaskId(), bleStackBondCallbacks(), &bleCentralCallbacks);
}

bool bleHciBegunState(void) {
  return bleHciBegun;
}

void bleHciSetBle5Handlers(void (*event)(gapRoleEvent_t *event), void (*poll)(void)) {
  bleBle5Event = event;
  bleBle5Poll = poll;
}

bool bleHciSetScanUser(uint8_t user, bool on, uint8_t phys) {
  if (!bleStackStarted()) {
    return false;
  }
  if (on) {
    bleScanUserPhys[user == HCI_SCAN_USER_EXTENDED ? 0 : 1] = phys;
    bleScanUsers |= user;
  } else {
    bleScanUsers &= ~user;
  }
  if (!bleScanNeeded()) {
    bleScanHalt();
    return true;
  }
  if (bleConnecting) {
    return true;  // after the connection attempt
  }
  return bleScanStart();
}

bool bleHciSetExtAdvertising(bool enable) {
  bleExtAdvertising = enable;
  if (!enable) {
    return bleSetAdvertising(false);
  }
  return HCI.leSetAdvertiseEnable(0x01) == 0;
}

int bleHciConnections(uint16_t handles[], int max) {
  int n = 0;
  for (int i = 0; i < CONN_NUM && n < max; i++) {
    if (bleConnections[i].handle != BLE_WCH_NO_CONNECTION) {
      handles[n++] = bleConnections[i].handle;
    }
  }
  return n;
}

bool bleHciRolesStarted(void) {
  return blePeripheralStarted && bleCentralStarted;
}

/* HCIClass */

HCIClass::HCIClass() :
  _debug(NULL),
  _recvIndex(0),
  _pendingPkt(0),
  _l2CapPduBufferSize(0)
{
}

HCIClass::~HCIClass()
{
}

int HCIClass::begin()
{
  if (!bleStackBegin()) {
    return 0;
  }
  // end() terminated the links, but their events can still be queued: keep the
  // link events for poll(), so ATT and L2CAP don't keep peers whose link is gone
  bleQueueDropReports();
  bleConnect.again = false;
  bleConnecting = false;
  // GATT.begin() follows: a new attribute list
  bleAttClear();
  bleHciBegun = true;
  return 1;
}

void HCIClass::end()
{
  // the stack can't be stopped: what ArduinoBLE set up ends
  if (bleStackStarted()) {
    // GATT.end() deleted the attributes: remove them from the stack first, as
    // stopping advertising and scanning below runs the stack
    bleAttClear();
  }
  // GAP's advertising flag outlives end() (GAP.cpp is ArduinoBLE's): poll() would
  // advertise again on a link-down event after the next begin()
  if (GAP.advertising()) {
    GAP.stopAdvertise();
  }
  // its scan state too: a queued report would still reach BLEDiscovered
  GAP.stopScan();
  bleQueueDropReports();
  bleHciBegun = false;
  bleScanWanted = false;
  bleScanUsers = 0;
  bleExtAdvertising = false;
  bleAdvertiseAfterSync = false;
  if (bleBle5Event != NULL) {
    bleBle5Event(NULL);  // BLEWch's scan and sync end too
  }
  if (bleStackStarted()) {
    bleSetAdvertising(false);
    bleScanHalt();
    leCancelConn();  // a pending connection attempt ends: connect() fails
    for (int i = 0; i < CONN_NUM; i++) {
      if (bleConnections[i].handle != BLE_WCH_NO_CONNECTION) {
        GAPRole_TerminateLink(bleConnections[i].handle);
      }
    }
  }
}

void HCIClass::poll()
{
  poll(0);
}

void HCIClass::poll(unsigned long timeout)
{
  uint32_t start = millis();
  do {
    // TMOS_SystemProcess() runs one task event per call: a few turns
    for (int i = 0; i < 8; i++) {
      bleStackProcess();
    }
    bleHciSync();
    // ArduinoBLE's calls wait in poll() (connect(), discoverAttributes(), reads):
    // the core's background work, such as TinyUSB's Serial, runs in yield()
    if (!bleStackBusy()) {
      yield();
      bleStackPairingPoll();
    }

    // encryption changes, like HCI's Encryption Change event
    for (int i = 0; i < CONN_NUM; i++) {
      uint16_t handle = bleConnections[i].handle;
      if (handle == BLE_WCH_NO_CONNECTION) {
        continue;
      }
      bool encrypted = linkDB_State(handle, LINK_ENCRYPTED) != 0;
      if (encrypted != bleConnections[i].encrypted) {
        // not before ATT has the connection (EVENT_LINK_UP below): then in the next turn
        if (ATT.setPeerEncryption(handle, encrypted ? PEER_ENCRYPTION::ENCRYPTED_AES
                                                    : PEER_ENCRYPTION::NO_ENCRYPTION)) {
          bleConnections[i].encrypted = encrypted;
        }
      }
    }

    // a scan goes on after a connection attempt
    if (bleConnect.again && bleHciBegun && !bleStackBusy()) {
      bleConnect.again = false;
      bleScanHalt();  // it went on when the link came up
      if (GAPRole_CentralEstablishLink(FALSE, FALSE, bleConnect.addressType, bleConnect.address) != SUCCESS) {
        bleConnecting = false;
      }
    }

    if (bleHciBegun && !bleStackBusy() && bleScanNeeded() && !bleScanRunning && !bleConnecting) {
      bleScanStart();
    }

    if (bleBle5Poll != NULL && !bleStackBusy()) {
      bleBle5Poll();  // BLEWch's BLE5 events
    }

    // what is queued now: a handler that waits (delay()) gets the stack to queue
    // more, which waits for the next poll
    uint8_t budget = bleQueueCount;
    while (bleQueueCount > 0 && budget-- > 0 && !bleQueueHeld(&bleQueue[bleQueueHead])) {
      // copied out first: a handler may poll again
      BLEHciEvent event = bleQueue[bleQueueHead];
      bleQueueHead = (bleQueueHead + 1) % QUEUE_NUM;
      bleQueueCount--;

      switch (event.kind) {
        case EVENT_ADVERTISING_REPORT:
          if (bleReportPass(event.type, event.addressType, event.address)) {
            GAP.handleLeAdvertisingReport(event.type, event.addressType, event.address, event.length,
                                          event.data, event.rssi);
          }
          break;
        case EVENT_LINK_UP:
          ATT.addConnection(event.handle, event.type, event.addressType, event.address, event.interval,
                            event.latency, event.supervisionTimeout, event.clockAccuracy);
          L2CAPSignaling.addConnection(event.handle, event.type, event.addressType, event.address,
                                       event.interval, event.latency, event.supervisionTimeout,
                                       event.clockAccuracy);
          break;
        case EVENT_LINK_DOWN:
          ATT.removeConnection(event.handle, event.supervisionTimeout);
          L2CAPSignaling.removeConnection(event.handle, event.supervisionTimeout);
          if (GAP.advertising() || bleExtAdvertising) {
            leSetAdvertiseEnable(0x01);
          }
          break;
      }
    }
  } while (timeout && millis() - start < timeout);
}

int HCIClass::reset()
{
  return 0;
}

int HCIClass::readLocalVersion(uint8_t& hciVer, uint16_t& hciRev, uint8_t& lmpVer, uint16_t& manufacturer,
                               uint16_t& lmpSubVer)
{
  // Bluetooth 5.3 (WCH's link layer), WCH's company identifier
  hciVer = 0x0c;
  hciRev = 0;
  lmpVer = 0x0c;
  manufacturer = 0x07d7;
  lmpSubVer = 0;
  return 0;
}

int HCIClass::readBdAddr(uint8_t addr[6])
{
  if (bleStackStarted()) {
    if (GAPRole_GetParameter(GAPROLE_BD_ADDR, addr) == SUCCESS) {
      memcpy(localAddr, addr, 6);
      return 0;
    }
  }
  // before BLE.begin(): the address the stack will use
  bleChipMacAddress(addr);
  return 0;
}

int HCIClass::readBdAddr()
{
  uint8_t addr[6];
  return readBdAddr(addr);
}

int HCIClass::readRssi(uint16_t handle)
{
  if (bleConnectionIndex(handle) < 0 || handle == BLE_WCH_NO_CONNECTION) {
    return 127;
  }
  // inside the stack's callbacks there's no waiting: the last value
  if (bleStackBusy()) {
    return handle == bleRssiHandle ? bleRssi : 127;
  }
  bleRssiHandle = handle;
  bleRssi = 127;
  if (GAPRole_ReadRssiCmd(handle) != SUCCESS) {
    return 127;
  }
  bleRssiPending = true;
  uint32_t start = millis();
  while (bleRssiPending && bleConnectionIndex(handle) >= 0 && millis() - start < 100) {
    bleStackProcess();
  }
  return bleRssi;
}

int HCIClass::setEventMask(uint64_t /*eventMask*/)
{
  return 0;
}

int HCIClass::setLeEventMask(uint64_t /*leEventMask*/)
{
  return 0;
}

int HCIClass::readLeBufferSize(uint16_t& pktLen, uint8_t& maxPkt)
{
  pktLen = bleStackMaxMtu() + 4;  // the link layer's data length
  maxPkt = 1;
  _maxPkt = maxPkt;
  ATT.setMaxMtu(bleStackMaxMtu());
  return 0;
}

int HCIClass::leSetRandomAddress(uint8_t /*addr*/[6])
{
  return -1;  // the stack uses the chip's public address
}

int HCIClass::leSetAdvertisingParameters(uint16_t minInterval, uint16_t maxInterval, uint8_t advType,
                                         uint8_t /*ownBdaddrType*/, uint8_t /*directBdaddrType*/,
                                         uint8_t /*directBdaddr*/[6], uint8_t chanMap, uint8_t filter)
{
  if (!bleStackStarted()) {
    return -1;
  }
  // the advertisement types of WCH's GAP (GAP_ADTYPE_*) are HCI's
  if (GAPRole_SetParameter(GAPROLE_ADV_EVENT_TYPE, sizeof(advType), &advType) != SUCCESS) {
    return -1;
  }
  GAPRole_SetParameter(GAPROLE_ADV_CHANNEL_MAP, sizeof(chanMap), &chanMap);
  GAPRole_SetParameter(GAPROLE_ADV_FILTER_POLICY, sizeof(filter), &filter);
  GAP_SetParamValue(TGAP_DISC_ADV_INT_MIN, minInterval);
  GAP_SetParamValue(TGAP_DISC_ADV_INT_MAX, maxInterval);
  return 0;
}

int HCIClass::leSetAdvertisingData(uint8_t length, uint8_t data[])
{
  if (!bleStackStarted()) {
    return -1;
  }
  return GAPRole_SetParameter(GAPROLE_ADVERT_DATA, length, data) == SUCCESS ? 0 : -1;
}

int HCIClass::leSetScanResponseData(uint8_t length, uint8_t data[])
{
  if (!bleStackStarted()) {
    return -1;
  }
  return GAPRole_SetParameter(GAPROLE_SCAN_RSP_DATA, length, data) == SUCCESS ? 0 : -1;
}

void bleHciSync(void) {
  if (!bleStackStarted() || bleStackBusy()) {
    return;
  }
  bleAttSync();
  if (bleAdvertiseAfterSync) {
    HCI.leSetAdvertiseEnable(0x01);  // refuses if a registration failed
  }
}

int HCIClass::leSetAdvertiseEnable(uint8_t enable)
{
  if (!bleStackStarted()) {
    return -1;
  }
  bleAdvertiseAfterSync = false;
  if (enable) {
    // the sketch's services must be in the stack before a central connects
    if (!bleAttSync()) {
      return -1;
    }
    if (bleAttPending()) {
      // in a handler: the stack runs and can't register them now
      bleAdvertiseAfterSync = true;
      return 0;
    }
    // a peripheral connection: a controller doesn't advertise connectable then
    for (int i = 0; i < CONN_NUM; i++) {
      if (bleConnections[i].handle != BLE_WCH_NO_CONNECTION && !bleConnections[i].central) {
        return 0;  // HCI.poll() enables it again after the disconnection
      }
    }
  }
  return bleSetAdvertising(enable) ? 0 : -1;
}

int HCIClass::leSetScanParameters(uint8_t type, uint16_t interval, uint16_t window, uint8_t /*ownBdaddrType*/,
                                  uint8_t /*filter*/)
{
  bleScanActive = type != 0;
  bleScanInterval = interval;
  bleScanWindow = window;
  return 0;
}

int HCIClass::leSetScanEnable(uint8_t enabled, uint8_t duplicates)
{
  if (!bleStackStarted()) {
    return -1;
  }
  if (!enabled) {
    bleScanWanted = false;
    if (!bleScanNeeded()) {
      bleScanHalt();
    } else if (!bleConnecting) {
      bleScanStart();  // for the other users
    }
    return 0;
  }
  bleScanFilterDuplicates = duplicates != 0;
  bleScanWanted = true;
  if (bleConnecting) {
    return 0;  // after the connection attempt
  }
  return bleScanStart() ? 0 : -1;
}

// a connection as central, or only one that is being closed
static bool bleCentralLink(bool closing) {
  for (int i = 0; i < CONN_NUM; i++) {
    if (bleConnections[i].handle != BLE_WCH_NO_CONNECTION && bleConnections[i].central &&
        (bleConnections[i].closing || !closing)) {
      return true;
    }
  }
  return false;
}

int HCIClass::leCreateConn(uint16_t interval, uint16_t window, uint8_t /*initiatorFilter*/,
                           uint8_t peerBdaddrType, uint8_t peerBdaddr[6], uint8_t /*ownBdaddrType*/,
                           uint16_t minInterval, uint16_t maxInterval, uint16_t latency,
                           uint16_t supervisionTimeout, uint16_t minCeLength, uint16_t maxCeLength)
{
  if (!bleStackStarted() || bleStackBusy() || bleConnecting) {
    return -1;
  }
  // the stack is set up for one connection as central: it would accept another attempt,
  // but never start or end it. One that is being closed is waited for.
  uint32_t start = millis();
  while (bleCentralLink(true) && millis() - start < 1000) {
    bleStackProcess();
  }
  if (bleCentralLink(false)) {
    return -1;
  }
  // the link layer doesn't scan and initiate at once
  bleScanHalt();

  GAP_SetParamValue(TGAP_CONN_EST_SCAN_INT, interval);
  GAP_SetParamValue(TGAP_CONN_EST_SCAN_WIND, window);
  GAP_SetParamValue(TGAP_CONN_EST_INT_MIN, minInterval);
  GAP_SetParamValue(TGAP_CONN_EST_INT_MAX, maxInterval);
  GAP_SetParamValue(TGAP_CONN_EST_LATENCY, latency);
  GAP_SetParamValue(TGAP_CONN_EST_SUPERV_TIMEOUT, supervisionTimeout);
  GAP_SetParamValue(TGAP_CONN_EST_MIN_CE_LEN, minCeLength);
  GAP_SetParamValue(TGAP_CONN_EST_MAX_CE_LEN, maxCeLength);

  bleConnect.addressType = peerBdaddrType;
  memcpy(bleConnect.address, peerBdaddr, B_ADDR_LEN);
  bleConnect.retries = CONNECT_RETRIES;
  bleConnect.again = false;
  bleConnecting = true;
  if (GAPRole_CentralEstablishLink(FALSE, FALSE, peerBdaddrType, peerBdaddr) != SUCCESS) {
    bleConnecting = false;
    if (bleScanNeeded()) {
      bleScanStart();
    }
    return -1;
  }
  return 0;
}

int HCIClass::leConnUpdate(uint16_t handle, uint16_t minInterval, uint16_t maxInterval, uint16_t latency,
                           uint16_t supervisionTimeout)
{
  if (bleConnectionIndex(handle) < 0 || handle == BLE_WCH_NO_CONNECTION) {
    return -1;
  }
  return GAPRole_UpdateLink(handle, minInterval, maxInterval, latency, supervisionTimeout) == SUCCESS ? 0 : -1;
}

int HCIClass::leCancelConn()
{
  bleConnect.retries = 0;
  uint16_t handle = BLE_WCH_NO_CONNECTION;
  if (bleQueueTakeLinkUp(&handle)) {
    disconnect(handle);  // connected, but not reported yet
  }
  if (!bleConnecting) {
    return 0;
  }
  if (bleConnect.again) {
    bleConnect.again = false;  // between two attempts
    bleConnecting = false;
  } else {
    // as in WCH's Central example. GAP_CONNHANDLE_INIT fails: this function only knows
    // the handles of connections, and every later attempt would fail.
    GAPRole_TerminateLink(INVALID_CONNHANDLE);
  }
  // the attempt ends with GAP_LINK_ESTABLISHED_EVENT (bleConnecting = false)
  uint32_t start = millis();
  while (bleConnecting && !bleStackBusy() && millis() - start < 500) {
    bleStackProcess();
  }
  bleConnecting = false;
  if (bleScanNeeded()) {
    bleScanStart();
  }
  return 0;
}

int HCIClass::leEncrypt(uint8_t* key, uint8_t* plaintext, uint8_t* /*status*/, uint8_t* ciphertext)
{
  // the byte order of ArduinoBLE's leEncrypt(): reversed, like HCI's
  uint8_t k[16], p[16], c[16];
  for (int i = 0; i < 16; i++) {
    k[15 - i] = key[i];
    p[15 - i] = plaintext[i];
  }
  if (LL_Encrypt(k, p, c) != SUCCESS) {
    return -1;
  }
  for (int i = 0; i < 16; i++) {
    ciphertext[15 - i] = c[i];
  }
  return 1;
}

int HCIClass::leRand(uint8_t rand[])
{
  bleRandomBytes(rand, 8);
  return 0;
}

AuthReq HCIClass::localAuthreq()
{
  return LOCAL_AUTHREQ;
}

uint8_t HCIClass::localIOCap()
{
  if (_displayCode != 0) {
    if (_binaryConfirmPairing != 0) {
      return IOCAP_DISPLAY_YES_NO;
    }
    return IOCAP_DISPLAY_ONLY;
  }
  return IOCAP_NO_INPUT_NO_OUTPUT;
}

// Address resolution and the keys of bonds: WCH's bond manager (in the flash)

void HCIClass::saveNewAddress(uint8_t /*addressType*/, uint8_t* /*address*/, uint8_t* /*peerIrk*/,
                              uint8_t* /*remoteIrk*/)
{
}

void HCIClass::leAddResolvingAddress(uint8_t /*addressType*/, uint8_t* /*address*/, uint8_t* /*peerIrk*/,
                                     uint8_t* /*remoteIrk*/)
{
}

int HCIClass::leStopResolvingAddresses()
{
  return 0;
}

int HCIClass::leStartResolvingAddresses()
{
  return 0;
}

int HCIClass::leReadPeerResolvableAddress(uint8_t /*peerAddressType*/, uint8_t* /*peerIdentityAddress*/,
                                          uint8_t* /*peerResolvableAddress*/)
{
  return -1;
}

void HCIClass::readStoredLKs()
{
}

int HCIClass::readStoredLK(uint8_t /*BD_ADDR*/[], uint8_t /*read_all*/)
{
  return 0;
}

void HCIClass::writeLK(uint8_t /*peerAddress*/[], uint8_t /*LK*/[])
{
}

int HCIClass::tryResolveAddress(uint8_t* /*BDAddr*/, uint8_t* /*address*/)
{
  return 0;
}

int HCIClass::getLTK(uint8_t* /*address*/, uint8_t* /*LTK*/)
{
  return 0;
}

int HCIClass::storeLTK(uint8_t* /*address*/, uint8_t* /*LTK*/)
{
  return 0;
}

int HCIClass::storeIRK(uint8_t* /*address*/, uint8_t* /*IRK*/)
{
  return 0;
}

// The stack builds the ATT and L2CAP packets itself: ATT_WCH.cpp

int HCIClass::sendAclPkt(uint16_t /*handle*/, uint8_t /*cid*/, uint8_t /*plen*/, void* /*data*/)
{
  return -1;
}

int HCIClass::disconnect(uint16_t handle)
{
  int index = bleConnectionIndex(handle);
  if (index < 0 || handle == BLE_WCH_NO_CONNECTION || GAPRole_TerminateLink(handle) != SUCCESS) {
    return -1;
  }
  bleConnections[index].closing = true;
  return 0;
}

void HCIClass::debug(Stream& stream)
{
  _debug = &stream;
}

void HCIClass::noDebug()
{
  _debug = NULL;
}

int HCIClass::sendCommand(uint16_t /*opcode*/, uint8_t /*plen*/, void* /*parameters*/)
{
  return -1;  // no HCI
}

void HCIClass::handleAclDataPkt(uint8_t /*plen*/, uint8_t /*pdata*/[])
{
}

void HCIClass::handleNumCompPkts(uint16_t /*handle*/, uint16_t /*numPkts*/)
{
}

void HCIClass::handleEventPkt(uint8_t /*plen*/, uint8_t /*pdata*/[])
{
}

void HCIClass::dumpPkt(const char* /*prefix*/, uint8_t /*plen*/, uint8_t /*pdata*/[])
{
}

#if !defined(FAKE_HCI)
HCIClass HCIObj;
HCIClass& HCI = HCIObj;
#endif

#endif  // ARDUINOBLE_WCH
