/*
  ArduinoBLE on WCH's BLE stack: BLEWch's BLE 5 functions

  Extended and periodic advertising are GAPRole parameters of the peripheral
  role (GAPROLE_ADV_EVENT_TYPE with an extended type, TGAP_ADV_*,
  GAPROLE_PERIODIC_ADVERT_*), as in WCH's SYNC_ADV example. Extended scanning
  is the central role's discovery on the chosen PHYs (HCI_WCH.cpp), which
  reports extended advertisements as GAP_EXT_ADV_DEVICE_INFO_EVENT; periodic
  sync is GAPRole_CreateSync() while that scan runs, as in WCH's SYNC_SCAN
  example.

  The stack's callbacks queue what they report; HCI.poll() (BLE.poll()) calls
  the sketch's handlers, as for ArduinoBLE's events. The state is allocated on
  first use, so that sketches without BLE 5 don't pay for it.
*/

#include "utility/wch/BLEChipWch.h"

#if defined(ARDUINOBLE_WCH)

#include "utility/wch/BLEWch.h"  // first: <functional> (BLEWch.h)

#include <new>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "utility/HCI.h"
#include "utility/wch/BLEStackWch.h"

// HCI's extended advertising report event type: what the stack reports
#define REPORT_CONNECTABLE 0x01
#define REPORT_SCANNABLE   0x02
#define REPORT_DIRECTED    0x04
#define REPORT_SCAN_RSP    0x08
#define REPORT_LEGACY      0x10

// reports waiting for BLE.poll(), each up to 255 bytes of data (later ones are
// dropped, like a controller with full buffers): -DARDUINOBLE_BLE5_QUEUE=n
#ifndef ARDUINOBLE_BLE5_QUEUE
#define ARDUINOBLE_BLE5_QUEUE ARDUINOBLE_WCH_BLE5_QUEUE
#endif
#define QUEUE_NUM ARDUINOBLE_BLE5_QUEUE

enum { EVENT_SCAN_RESULT, EVENT_SYNC_ESTABLISHED, EVENT_PERIODIC_REPORT, EVENT_SYNC_LOST };

struct BLEWch5Event {
  uint8_t kind;
  uint16_t syncHandle;
  BLEWchAdvertisedDevice device;  // the sync's and the periodic report's fields too
};

struct BLEWch5State {
  // extended advertising
  uint8_t advType = GAP_ADTYPE_EXT_CONN_UNDIRECT;
  uint8_t primaryPhy = GAP_PHY_VAL_LE_1M;
  uint8_t secondaryPhy = GAP_PHY_VAL_LE_1M;
  uint8_t sid = 0;
  uint16_t advIntervalMin = 160;
  uint16_t advIntervalMax = 160;
  uint16_t periodicIntervalMin = 160;
  uint16_t periodicIntervalMax = 160;
  bool periodicTxPower = false;
  // extended scanning
  bool scanning = false;
  bool scanTimed = false;
  uint32_t scanStart = 0;
  uint32_t scanDuration = 0;
  bool syncCreating = false;
  uint16_t syncHandle = 0xFFFF;  // the established sync (one at a time), 0xFFFF: none
  uint8_t periodicDataStatus = 0;  // of the report whose handler runs
  bool syncScanDone = false;  // the scan for the sync can stop (in HCI.poll())
  BLEWchClass::ScanResultHandler scanResult;
  BLEWchClass::PeriodicSyncHandler periodicSync;
  BLEWchClass::PeriodicReportHandler periodicReport;
  BLEWchClass::PeriodicLostHandler periodicLost;
  // what the stack's callbacks report
  BLEWch5Event queue[QUEUE_NUM];
  uint8_t queueHead = 0;
  uint8_t queueCount = 0;
  bool dispatching = false;
};

static BLEWch5State *ble5 = NULL;

static void ble5Event(gapRoleEvent_t *event);
static void ble5Poll(void);

static BLEWch5State *ble5State(void) {
  if (ble5 == NULL) {
    ble5 = new (std::nothrow) BLEWch5State();  // NULL when the heap is full
    if (ble5 != NULL) {
      bleHciSetBle5Handlers(ble5Event, ble5Poll);
    }
  }
  return ble5;
}

/* addresses: little-endian in the stack, text MSB first */

static String ble5AddressText(const uint8_t address[6]) {
  char text[18];
  snprintf(text, sizeof(text), "%02x:%02x:%02x:%02x:%02x:%02x", address[5], address[4], address[3], address[2],
           address[1], address[0]);
  return String(text);
}

static bool ble5AddressParse(const String &text, uint8_t address[6]) {
  if (text.length() != 17) {
    return false;
  }
  for (int i = 0; i < 6; i++) {
    char hex[3] = {text[i * 3], text[i * 3 + 1], 0};
    char *end;
    address[5 - i] = (uint8_t)strtoul(hex, &end, 16);
    if (end != hex + 2) {
      return false;
    }
  }
  return true;
}

static BLEPhy ble5Phy(uint8_t phy) {
  return phy == GAP_PHY_VAL_LE_2M ? BLEPhy::PHY_2M : phy == GAP_PHY_VAL_LE_CODED ? BLEPhy::PHY_Coded : BLEPhy::PHY_1M;
}

/* the stack's callback (from TMOS_SystemProcess()) */

// makes room for a sync event: without the oldest report
static bool ble5QueueDropReport(void) {
  // the first event is in use while its handler runs
  for (uint8_t i = ble5->dispatching ? 1 : 0; i < ble5->queueCount; i++) {
    uint8_t kind = ble5->queue[(ble5->queueHead + i) % QUEUE_NUM].kind;
    if (kind != EVENT_SCAN_RESULT && kind != EVENT_PERIODIC_REPORT) {
      continue;
    }
    for (; i + 1 < ble5->queueCount; i++) {
      ble5->queue[(ble5->queueHead + i) % QUEUE_NUM] = ble5->queue[(ble5->queueHead + i + 1) % QUEUE_NUM];
    }
    ble5->queueCount--;
    return true;
  }
  return false;
}

static BLEWch5Event *ble5QueueAdd(uint8_t kind) {
  bool report = kind == EVENT_SCAN_RESULT || kind == EVENT_PERIODIC_REPORT;
  if (ble5->queueCount >= QUEUE_NUM && (report || !ble5QueueDropReport())) {
    return NULL;  // dropped, like a controller with full buffers
  }
  BLEWch5Event *event = &ble5->queue[(ble5->queueHead + ble5->queueCount) % QUEUE_NUM];
  ble5->queueCount++;
  event->kind = kind;
  event->syncHandle = 0;
  memset(&event->device, 0, offsetof(BLEWchAdvertisedDevice, _data));
  event->device._sid = 0xFF;
  event->device._txPower = 127;
  event->device._primaryPhy = GAP_PHY_VAL_LE_1M;
  event->device._secondaryPhy = GAP_PHY_VAL_LE_1M;
  return event;
}

static void ble5Event(gapRoleEvent_t *event) {
  if (event == NULL) {
    // BLE.end(): the scan and the sync being created end, the handlers stay
    if (ble5->syncCreating) {
      GAPRole_CancelSync();
    }
    // CancelSync() only stops a sync being created: an established train keeps
    // delivering reports until it is terminated
    if (ble5->syncHandle != 0xFFFF) {
      GAPRole_TerminateSync(ble5->syncHandle);
      ble5->syncHandle = 0xFFFF;
    }
    ble5->scanning = false;
    ble5->syncCreating = false;
    ble5->syncScanDone = false;
    ble5->queueCount = ble5->dispatching ? 1 : 0;  // the event whose handler runs
    return;
  }
  switch (event->gap.opcode) {
    case GAP_DEVICE_INFO_EVENT: {
      if (!ble5->scanning) {
        return;
      }
      gapDeviceInfoEvent_t *info = &event->deviceInfo;
      BLEWch5Event *queued = ble5QueueAdd(EVENT_SCAN_RESULT);
      if (queued == NULL) {
        return;
      }
      static const uint8_t types[] = {
        REPORT_LEGACY | REPORT_CONNECTABLE | REPORT_SCANNABLE,  // ADV_IND
        REPORT_LEGACY | REPORT_CONNECTABLE | REPORT_DIRECTED,   // ADV_DIRECT_IND
        REPORT_LEGACY | REPORT_SCANNABLE,                       // ADV_SCAN_IND
        REPORT_LEGACY,                                          // ADV_NONCONN_IND
        REPORT_LEGACY | REPORT_SCANNABLE | REPORT_SCAN_RSP,     // SCAN_RSP
      };
      BLEWchAdvertisedDevice &device = queued->device;
      device._eventType = info->eventType < sizeof(types) ? types[info->eventType] : REPORT_LEGACY;
      device._addressType = info->addrType;
      memcpy(device._address, info->addr, 6);
      device._rssi = info->rssi;
      device._length = info->dataLen;
      memcpy(device._data, info->pEvtData, info->dataLen);
      break;
    }
    case GAP_EXT_ADV_DEVICE_INFO_EVENT: {
      if (!ble5->scanning) {
        return;
      }
      gapExtAdvDeviceInfoEvent_t *info = &event->deviceExtAdvInfo;
      BLEWch5Event *queued = ble5QueueAdd(EVENT_SCAN_RESULT);
      if (queued == NULL) {
        return;
      }
      BLEWchAdvertisedDevice &device = queued->device;
      device._eventType = bleHciExtReportFlags(info->eventType);
      device._dataStatus = (info->eventType & GAP_ADRPT_EXT_DATA_MASK) >> 5;
      device._addressType = info->addrType;
      memcpy(device._address, info->addr, 6);
      device._primaryPhy = info->primaryPHY;
      device._secondaryPhy = info->secondaryPHY ? info->secondaryPHY : GAP_PHY_VAL_LE_1M;
      device._sid = info->advertisingSID;
      device._txPower = info->txPower;
      device._rssi = info->rssi;
      device._periodicInterval = info->periodicAdvInterval;
      device._length = info->dataLen;
      memcpy(device._data, info->pEvtData, info->dataLen);
      break;
    }
    case GAP_SYNC_ESTABLISHED_EVENT: {
      gapSyncEstablishedEvent_t *info = &event->syncEstEvt;
      // the scan stops in HCI.poll(): not from inside the stack's task loop
      ble5->syncCreating = false;
      ble5->syncScanDone = true;
      if (info->status != SUCCESS) {
        return;
      }
      ble5->syncHandle = info->syncHandle;
      BLEWch5Event *queued = ble5QueueAdd(EVENT_SYNC_ESTABLISHED);
      if (queued == NULL) {
        return;
      }
      queued->syncHandle = info->syncHandle;
      queued->device._sid = info->advertisingSID;
      queued->device._addressType = info->devAddrType;
      memcpy(queued->device._address, info->devAddr, 6);
      queued->device._secondaryPhy = info->advertisingPHY;
      queued->device._periodicInterval = info->periodicInterval;
      break;
    }
    case GAP_PERIODIC_ADV_DEVICE_INFO_EVENT: {
      gapPeriodicAdvDeviceInfoEvent_t *info = &event->devicePeriodicInfo;
      BLEWch5Event *queued = ble5QueueAdd(EVENT_PERIODIC_REPORT);
      if (queued == NULL) {
        return;
      }
      queued->syncHandle = info->syncHandle;
      queued->device._rssi = info->rssi;
      queued->device._txPower = info->txPower;
      queued->device._length = info->dataLength;
      queued->device._dataStatus = info->dataStatus;
      memcpy(queued->device._data, info->pEvtData, info->dataLength);
      break;
    }
    case GAP_SYNC_LOST_EVENT: {
      if (event->syncLostEvt.syncHandle == ble5->syncHandle) {
        ble5->syncHandle = 0xFFFF;
      }
      BLEWch5Event *queued = ble5QueueAdd(EVENT_SYNC_LOST);
      if (queued != NULL) {
        queued->syncHandle = event->syncLostEvt.syncHandle;
      }
      break;
    }
    default:
      break;
  }
}

/* HCI.poll() */

static void ble5Poll(void) {
  if (ble5->syncScanDone) {
    ble5->syncScanDone = false;
    bleHciSetScanUser(HCI_SCAN_USER_SYNC, false, 0);
  }
  if (ble5->scanning && ble5->scanTimed && millis() - ble5->scanStart >= ble5->scanDuration) {
    // the scan ends; what it found before goes to the handler below
    ble5->scanning = false;
    bleHciSetScanUser(HCI_SCAN_USER_EXTENDED, false, 0);
  }
  // a handler that polls again dispatches nothing: the event stays in its slot
  // until its handler returns (no copy on the stack, which is 1 KB on a CH58x)
  if (ble5->dispatching) {
    return;
  }
  ble5->dispatching = true;
  // what is queued now: a handler that waits (delay()) gets the stack to queue
  // more, which waits for the next poll
  uint8_t budget = ble5->queueCount;
  while (ble5->queueCount > 0 && budget-- > 0) {
    const BLEWch5Event &event = ble5->queue[ble5->queueHead];
    const BLEWchAdvertisedDevice &device = event.device;
    switch (event.kind) {
      case EVENT_SCAN_RESULT:
        // queued only while scanning; stopping and starting a scan remove them
        if (ble5->scanResult) {
          ble5->scanResult(device);
        }
        break;
      case EVENT_SYNC_ESTABLISHED:
        if (ble5->periodicSync) {
          ble5->periodicSync(event.syncHandle, device._sid, ble5AddressText(device._address),
                             ble5Phy(device._secondaryPhy), device._periodicInterval);
        }
        break;
      case EVENT_PERIODIC_REPORT:
        if (ble5->periodicReport) {
          ble5->periodicDataStatus = device._dataStatus;
          ble5->periodicReport(event.syncHandle, device._rssi, device._txPower, device._data, device._length);
        }
        break;
      case EVENT_SYNC_LOST:
        if (ble5->periodicLost) {
          ble5->periodicLost(event.syncHandle);
        }
        break;
    }
    ble5->queueHead = (ble5->queueHead + 1) % QUEUE_NUM;
    ble5->queueCount--;
  }
  ble5->dispatching = false;
}

/* BLEWchAdvertisedDevice */

String BLEWchAdvertisedDevice::getAddress() const {
  return ble5AddressText(_address);
}

uint8_t BLEWchAdvertisedDevice::getAddressType() const {
  return _addressType;
}

// the local name from the advertising data: complete (0x09), else shortened (0x08)
static bool ble5Name(const uint8_t *data, size_t length, String *name) {
  bool found = false;
  for (size_t i = 0; i + 1 < length && data[i] != 0; i += data[i] + 1) {
    uint8_t len = data[i], type = data[i + 1];
    if (i + 1 + len > length) {
      break;
    }
    if (type == 0x09 || (type == 0x08 && !found)) {
      if (name != NULL) {
        *name = "";
        for (uint8_t j = 1; j < len; j++) {
          *name += (char)data[i + 1 + j];
        }
      }
      found = true;
      if (type == 0x09) {
        break;
      }
    }
  }
  return found;
}

bool BLEWchAdvertisedDevice::haveName() const {
  return ble5Name(_data, _length, NULL);
}

String BLEWchAdvertisedDevice::getName() const {
  String name;
  ble5Name(_data, _length, &name);
  return name;
}

int8_t BLEWchAdvertisedDevice::getRSSI() const {
  return _rssi;
}

int8_t BLEWchAdvertisedDevice::getTxPower() const {
  return _txPower;
}

BLEPhy BLEWchAdvertisedDevice::getPrimaryPhy() const {
  return ble5Phy(_primaryPhy);
}

BLEPhy BLEWchAdvertisedDevice::getSecondaryPhy() const {
  return ble5Phy(_secondaryPhy);
}

uint8_t BLEWchAdvertisedDevice::getAdvSID() const {
  return _sid;
}

uint8_t BLEWchAdvertisedDevice::getDataStatus() const {
  return _dataStatus;
}

uint16_t BLEWchAdvertisedDevice::getPeriodicInterval() const {
  return _periodicInterval;
}

bool BLEWchAdvertisedDevice::isLegacyAdvertisement() const {
  return _eventType & REPORT_LEGACY;
}

bool BLEWchAdvertisedDevice::isConnectable() const {
  return _eventType & REPORT_CONNECTABLE;
}

bool BLEWchAdvertisedDevice::isScannable() const {
  return _eventType & REPORT_SCANNABLE;
}

bool BLEWchAdvertisedDevice::isScanResponse() const {
  return _eventType & REPORT_SCAN_RSP;
}

const uint8_t *BLEWchAdvertisedDevice::getPayload() const {
  return _data;
}

size_t BLEWchAdvertisedDevice::getPayloadLength() const {
  return _length;
}

/* extended advertising */

static uint8_t ble5PhyValue(BLEPhy phy) {
  return phy == BLEPhy::PHY_2M ? GAP_PHY_VAL_LE_2M : phy == BLEPhy::PHY_Coded ? GAP_PHY_VAL_LE_CODED : GAP_PHY_VAL_LE_1M;
}

void BLEWchClass::setExtType(uint8_t instance, BLEAdvType type) {
  if (instance != 0 || ble5State() == NULL) {
    return;
  }
  switch (type) {
    case BLEAdvType::ConnectableScannable:
      ble5->advType = GAP_ADTYPE_EXT_CONN_UNDIRECT;
      break;
    case BLEAdvType::ScannableUndirected:
      ble5->advType = GAP_ADTYPE_EXT_SCAN_UNDIRECT;
      break;
    case BLEAdvType::NonConnectable:
      ble5->advType = GAP_ADTYPE_EXT_NONCONN_NONSCAN_UNDIRECT;
      break;
    default:
      break;  // directed: ArduinoBLE has no peer address for it
  }
}

void BLEWchClass::setExtPhy(uint8_t instance, BLEPhy primaryPhy, BLEPhy secondaryPhy) {
  if (instance != 0 || ble5State() == NULL) {
    return;
  }
  // the primary advertising channels: 1M or Coded
  ble5->primaryPhy = primaryPhy == BLEPhy::PHY_Coded ? GAP_PHY_VAL_LE_CODED : GAP_PHY_VAL_LE_1M;
  ble5->secondaryPhy = ble5PhyValue(secondaryPhy);
}

void BLEWchClass::setExtInterval(uint8_t instance, uint16_t minInterval, uint16_t maxInterval) {
  if (instance != 0 || ble5State() == NULL) {
    return;
  }
  ble5->advIntervalMin = minInterval;
  ble5->advIntervalMax = maxInterval;
}

void BLEWchClass::setExtSID(uint8_t instance, uint8_t sid) {
  if (instance != 0 || ble5State() == NULL) {
    return;
  }
  ble5->sid = sid & 0x0F;
}

// the data of an extended type: the type first (a legacy type takes 31 bytes)
static bool ble5SetData(uint16_t param, const uint8_t *data, size_t length) {
  if (!bleStackStarted() || ble5State() == NULL || length > B_MAX_ADV_EXT_LEN) {
    return false;
  }
  if (param != GAPROLE_PERIODIC_ADVERT_DATA &&
      GAPRole_SetParameter(GAPROLE_ADV_EVENT_TYPE, sizeof(ble5->advType), &ble5->advType) != SUCCESS) {
    return false;
  }
  return GAPRole_SetParameter(param, length, (void *)data) == SUCCESS;
}

// ArduinoBLE's advertising data, encoded (its encoder is protected)
class BLEWchAdvertisingData : public BLEAdvertisingData {
public:
  explicit BLEWchAdvertisingData(const BLEAdvertisingData &data) {
    copy(data);
  }
  bool set(uint16_t param) {
    return updateData() && ble5SetData(param, data(), dataLength());
  }
};

bool BLEWchClass::setExtAdvertisementData(uint8_t instance, const BLEAdvertisingData &data) {
  return instance == 0 && BLEWchAdvertisingData(data).set(GAPROLE_ADVERT_DATA);
}

bool BLEWchClass::setExtAdvertisementData(uint8_t instance, const uint8_t *data, size_t length) {
  return instance == 0 && ble5SetData(GAPROLE_ADVERT_DATA, data, length);
}

bool BLEWchClass::setExtScanResponseData(uint8_t instance, const BLEAdvertisingData &data) {
  return instance == 0 && BLEWchAdvertisingData(data).set(GAPROLE_SCAN_RSP_DATA);
}

bool BLEWchClass::setExtScanResponseData(uint8_t instance, const uint8_t *data, size_t length) {
  return instance == 0 && ble5SetData(GAPROLE_SCAN_RSP_DATA, data, length);
}

bool BLEWchClass::startExtended(uint8_t instance, uint32_t durationMs, uint8_t maxEvents) {
  if (instance != 0 || !bleStackStarted() || ble5State() == NULL) {
    return false;
  }
  bleHciSetExtAdvertising(false);  // the parameters change only while it's off
  if (GAPRole_SetParameter(GAPROLE_ADV_EVENT_TYPE, sizeof(ble5->advType), &ble5->advType) != SUCCESS) {
    return false;
  }
  GAP_SetParamValue(TGAP_ADV_PRIMARY_PHY, ble5->primaryPhy);
  GAP_SetParamValue(TGAP_ADV_SECONDARY_PHY, ble5->secondaryPhy);
  GAP_SetParamValue(TGAP_ADV_ADVERTISING_SID, ble5->sid);
  GAP_SetParamValue(TGAP_DISC_ADV_INT_MIN, ble5->advIntervalMin);
  GAP_SetParamValue(TGAP_DISC_ADV_INT_MAX, ble5->advIntervalMax);
  // n * 10 ms, rounded up; 0: no limit. Divided first: durationMs + 9 can overflow.
  uint32_t duration = durationMs / 10 + (durationMs % 10 != 0);
  GAP_SetParamValue(TGAP_ADV_ADVERTISING_DURATION, duration > 0xFFFF ? 0xFFFF : duration);
  GAP_SetParamValue(TGAP_ADV_MAX_EVENTS, maxEvents);
  return bleHciSetExtAdvertising(true);
}

bool BLEWchClass::stopExtended(uint8_t instance) {
  if (instance != 0 || !bleStackStarted()) {
    return false;
  }
  return bleHciSetExtAdvertising(false);
}

/* periodic advertising */

void BLEWchClass::setPeriodicAdvInterval(uint8_t instance, uint16_t minInterval, uint16_t maxInterval) {
  if (instance != 0 || ble5State() == NULL) {
    return;
  }
  ble5->periodicIntervalMin = minInterval;
  ble5->periodicIntervalMax = maxInterval;
}

void BLEWchClass::setPeriodicAdvTxPower(uint8_t instance, bool include) {
  if (instance != 0 || ble5State() == NULL) {
    return;
  }
  ble5->periodicTxPower = include;
}

bool BLEWchClass::setPeriodicAdvData(uint8_t instance, const BLEAdvertisingData &data) {
  return instance == 0 && BLEWchAdvertisingData(data).set(GAPROLE_PERIODIC_ADVERT_DATA);
}

bool BLEWchClass::setPeriodicAdvData(uint8_t instance, const uint8_t *data, size_t length) {
  return instance == 0 && ble5SetData(GAPROLE_PERIODIC_ADVERT_DATA, data, length);
}

bool BLEWchClass::startPeriodicAdv(uint8_t instance) {
  if (instance != 0 || !bleStackStarted() || ble5State() == NULL) {
    return false;
  }
  GAP_SetParamValue(TGAP_PERIODIC_ADV_INT_MIN, ble5->periodicIntervalMin);
  GAP_SetParamValue(TGAP_PERIODIC_ADV_INT_MAX, ble5->periodicIntervalMax);
  GAP_SetParamValue(TGAP_PERIODIC_ADV_PROPERTIES, ble5->periodicTxPower ? GAP_PERI_PROPERTIES_INCLUDE_TXPOWER : 0);
  uint8_t enable = TRUE | (1 << 1);  // with the ADI field, as WCH's example
  return GAPRole_SetParameter(GAPROLE_PERIODIC_ADVERT_ENABLED, sizeof(enable), &enable) == SUCCESS;
}

bool BLEWchClass::stopPeriodicAdv(uint8_t instance) {
  if (instance != 0 || !bleStackStarted()) {
    return false;
  }
  uint8_t enable = FALSE;
  return GAPRole_SetParameter(GAPROLE_PERIODIC_ADVERT_ENABLED, sizeof(enable), &enable) == SUCCESS;
}

/* extended scanning */

void BLEWchClass::onExtendedScanResult(ScanResultHandler handler) {
  if (ble5State() != NULL) {
    ble5->scanResult = handler;
  }
}

// the queued scan results: a new scan (other PHYs) must not get them; the first
// event stays while its handler runs
static void ble5DropScanResults(void) {
  for (uint8_t i = ble5->dispatching ? 1 : 0; i < ble5->queueCount;) {
    if (ble5->queue[(ble5->queueHead + i) % QUEUE_NUM].kind == EVENT_SCAN_RESULT) {
      for (uint8_t j = i; j + 1 < ble5->queueCount; j++) {
        ble5->queue[(ble5->queueHead + j) % QUEUE_NUM] = ble5->queue[(ble5->queueHead + j + 1) % QUEUE_NUM];
      }
      ble5->queueCount--;
    } else {
      i++;
    }
  }
}

bool BLEWchClass::startExtendedScan(uint32_t durationMs, bool scan1M, bool scanCoded, bool active) {
  if (!bleStackStarted() || ble5State() == NULL || (!scan1M && !scanCoded)) {
    return false;
  }
  uint8_t phys = (scan1M ? GAP_PHY_BIT_LE_1M : 0) | (scanCoded ? GAP_PHY_BIT_LE_CODED : 0);
  // the scan's other settings are ArduinoBLE's (BLE.scan()): active or passive
  HCI.leSetScanParameters(active ? 0x01 : 0x00, 0x0010, 0x0010, 0x00, 0x00);
  ble5DropScanResults();  // of an earlier scan
  ble5->scanning = true;
  ble5->scanTimed = durationMs != 0;
  ble5->scanStart = millis();
  ble5->scanDuration = durationMs;
  if (!bleHciSetScanUser(HCI_SCAN_USER_EXTENDED, true, phys)) {
    ble5->scanning = false;
    bleHciSetScanUser(HCI_SCAN_USER_EXTENDED, false, 0);  // else HCI.poll() would start it
    return false;
  }
  return true;
}

bool BLEWchClass::stopExtendedScan() {
  if (ble5 == NULL || !ble5->scanning) {
    return true;
  }
  ble5->scanning = false;
  ble5DropScanResults();
  return bleHciSetScanUser(HCI_SCAN_USER_EXTENDED, false, 0);
}

bool BLEWchClass::isExtendedScanning() const {
  return ble5 != NULL && ble5->scanning;
}

/* periodic sync */

void BLEWchClass::onPeriodicSync(PeriodicSyncHandler handler) {
  if (ble5State() != NULL) {
    ble5->periodicSync = handler;
  }
}

void BLEWchClass::onPeriodicReport(PeriodicReportHandler handler) {
  if (ble5State() != NULL) {
    ble5->periodicReport = handler;
  }
}

void BLEWchClass::onPeriodicLost(PeriodicLostHandler handler) {
  if (ble5State() != NULL) {
    ble5->periodicLost = handler;
  }
}

bool BLEWchClass::createPeriodicSync(const BLEWchAdvertisedDevice &device, uint16_t skipCount, uint16_t timeoutMs) {
  return createPeriodicSync(device.getAddress(), device.getAdvSID(), skipCount, timeoutMs, device.getAddressType());
}

bool BLEWchClass::createPeriodicSync(const String &address, uint8_t sid, uint16_t skipCount, uint16_t timeoutMs,
                                     uint8_t addressType) {
  if (!bleStackStarted() || ble5State() == NULL || ble5->syncCreating) {
    return false;
  }
  gapCreateSync_t sync;
  memset(&sync, 0, sizeof(sync));
  if (!ble5AddressParse(address, sync.addr)) {
    return false;
  }
  sync.options = 0;  // this advertiser, all reports
  sync.advertising_SID = sid;
  sync.addrType = addressType;
  sync.skip = skipCount;
  uint32_t timeout = timeoutMs / 10;  // n * 10 ms
  sync.syncTimeout = timeout < 0x000A ? 0x000A : timeout > 0x4000 ? 0x4000 : timeout;
  // the controller finds the train while it scans: on both primary PHYs
  bleHciSetScanUser(HCI_SCAN_USER_SYNC, true, GAP_PHY_BIT_LE_1M | GAP_PHY_BIT_LE_CODED);
  if (GAPRole_CreateSync(&sync) != SUCCESS) {
    bleHciSetScanUser(HCI_SCAN_USER_SYNC, false, 0);
    return false;
  }
  ble5->syncCreating = true;
  return true;
}

bool BLEWchClass::cancelPeriodicSyncCreate() {
  if (ble5 == NULL || !ble5->syncCreating) {
    return true;
  }
  ble5->syncCreating = false;
  GAPRole_CancelSync();
  return bleHciSetScanUser(HCI_SCAN_USER_SYNC, false, 0);
}

uint8_t BLEWchClass::periodicReportDataStatus() const {
  return ble5 != NULL ? ble5->periodicDataStatus : 0;
}

bool BLEWchClass::terminatePeriodicSync(uint16_t syncHandle) {
  if (!bleStackStarted()) {
    return false;
  }
  if (GAPRole_TerminateSync(syncHandle) != SUCCESS) {
    return false;
  }
  if (ble5 != NULL && syncHandle == ble5->syncHandle) {
    ble5->syncHandle = 0xFFFF;
  }
  return true;
}

#endif  // ARDUINOBLE_WCH
