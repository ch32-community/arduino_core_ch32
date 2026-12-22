/*
  ArduinoBLE on WCH's BLE stack: what the WCH chips can do beyond ArduinoBLE's
  API. The names follow arduino-esp32's BLE library where it has the same
  function (BLE.setPower(), BLESecurity::setStaticPassKey(), ...).

    #include <ArduinoBLE.h>
    #include <utility/wch/BLEWch.h>

    BLEWch.setPower(7);
    BLEWch.setStaticPassKey(123456);

  BLE 5: extended advertising (2M and Coded PHY, up to 460 bytes of data),
  periodic advertising, extended scanning and periodic sync, named like
  arduino-esp32's BLEAdvertising and BLEScan. The stack has one advertising
  set: the instance is always 0, and extended advertising replaces
  BLE.advertise() (and the other way round).
*/

#ifndef _BLE_WCH_H_
#define _BLE_WCH_H_

// first: some SDKs (CH58x) define min()/max() macros, which <functional> can't take
#include <functional>

#include <ArduinoBLE.h>

// PHYs (arduino-esp32's BLEPhy)
enum class BLEPhy : uint8_t {
  PHY_1M = 1,     // 1 Mbit/s, what BLE 4 devices use
  PHY_2M = 2,     // 2 Mbit/s: faster, shorter range
  PHY_Coded = 3,  // 125 kbit/s: long range
};

// advertising types (arduino-esp32's BLEAdvType); extended advertising has no
// connectable and scannable type: ConnectableScannable is connectable there
enum class BLEAdvType : uint8_t {
  ConnectableScannable,
  ConnectableDirected,
  ScannableUndirected,
  NonConnectable,
  DirectedHighDuty,
  DirectedLowDuty,
};

// a device found by the extended scan (arduino-esp32's BLEAdvertisedDevice)
class BLEWchAdvertisedDevice {
public:
  String getAddress() const;        // "aa:bb:cc:dd:ee:ff"
  uint8_t getAddressType() const;   // 0: public, 1: random
  bool haveName() const;
  String getName() const;           // the local name, "" if none
  int8_t getRSSI() const;
  int8_t getTxPower() const;        // 127: not in the advertisement
  BLEPhy getPrimaryPhy() const;
  BLEPhy getSecondaryPhy() const;   // PHY_1M for a legacy advertisement
  uint8_t getAdvSID() const;        // advertising set; 0xFF: none (legacy)
  uint16_t getPeriodicInterval() const;  // periodic advertising, n * 1.25 ms; 0: none
  bool isLegacyAdvertisement() const;
  bool isConnectable() const;
  bool isScannable() const;
  bool isScanResponse() const;
  const uint8_t *getPayload() const;  // the advertising data
  size_t getPayloadLength() const;
  // 0: complete; 1: incomplete, more reports with the rest follow; 2: incomplete,
  // truncated (as in HCI's LE Extended Advertising Report)
  uint8_t getDataStatus() const;

  // internal
  uint8_t _address[6];
  uint8_t _addressType;
  uint8_t _eventType;
  uint8_t _primaryPhy;
  uint8_t _secondaryPhy;
  uint8_t _sid;
  int8_t _txPower;
  int8_t _rssi;
  uint16_t _periodicInterval;
  uint8_t _length;
  uint8_t _dataStatus;
  uint8_t _data[255];
};

class BLEWchClass {
public:
  // true between BLE.begin() and BLE.end() (arduino-esp32: BLE.isInitialized())
  bool isInitialized() const;

  // transmit power in dBm, the chip's next lower level (CH32V208: 7, 6, 5, 4,
  // 3, 2, 1, 0, -3, -5, -10 or -18); getPower(): the level set. Default 0 dBm.
  // Also before BLE.begin().
  // (arduino-esp32: BLE.setPower(), BLE.getPower())
  void setPower(int8_t txPowerDbm);
  int8_t getPower() const;

  // passkey pairing with a fixed 6-digit passkey, which the peer enters; also
  // without BLE.setDisplayCode() (which then shows it). setRandomPassKey():
  // back to a new random passkey per pairing (with BLE.setDisplayCode()).
  // getPassKey(): the fixed passkey, or the last random one (0: none yet).
  // (arduino-esp32: BLESecurity::setStaticPassKey(), setRandomPassKey(), getPassKey())
  void setStaticPassKey(uint32_t passkey);
  void setRandomPassKey();
  uint32_t getPassKey() const;

  // deletes all bonds (pairings) from the flash; after BLE.begin()
  // (arduino-esp32: BLESecurity::deleteAllBonds())
  bool deleteAllBonds();

  // ATT MTU of a connection (23 until the peers exchange MTUs); a notification
  // or write carries up to MTU - 3 bytes. 0: not connected.
  // (arduino-esp32: BLEConnInfo::getMTU())
  uint16_t getMTU(const BLEDevice &peer) const;
  // the smallest ATT MTU of all connections (0: none), e.g. for a notification
  // that has to reach every subscriber in full
  uint16_t getMinMTU() const;

  /* BLE 5: extended advertising (arduino-esp32's BLEAdvertising). After
     BLE.begin(); instance: 0. The setters take effect with startExtended(). */

  // default ConnectableScannable (connectable: BLE.addService() first)
  void setExtType(uint8_t instance, BLEAdvType type);
  // primary: PHY_1M or PHY_Coded, secondary: any; default 1M, 1M
  void setExtPhy(uint8_t instance, BLEPhy primaryPhy, BLEPhy secondaryPhy);
  // advertising interval, n * 0.625 ms; default 160 (100 ms)
  void setExtInterval(uint8_t instance, uint16_t minInterval, uint16_t maxInterval);
  // the advertising set ID (0-15) that scanners see; default 0
  void setExtSID(uint8_t instance, uint8_t sid);
  // up to 460 bytes of advertising data (scan response: ScannableUndirected)
  bool setExtAdvertisementData(uint8_t instance, const BLEAdvertisingData &data);
  bool setExtAdvertisementData(uint8_t instance, const uint8_t *data, size_t length);
  bool setExtScanResponseData(uint8_t instance, const BLEAdvertisingData &data);
  bool setExtScanResponseData(uint8_t instance, const uint8_t *data, size_t length);
  // durationMs: 0 = until stopExtended(); maxEvents: 0 = no limit
  bool startExtended(uint8_t instance, uint32_t durationMs = 0, uint8_t maxEvents = 0);
  bool stopExtended(uint8_t instance);

  /* periodic advertising, on top of non-connectable extended advertising */

  // n * 1.25 ms; default 160 (200 ms)
  void setPeriodicAdvInterval(uint8_t instance, uint16_t minInterval, uint16_t maxInterval);
  void setPeriodicAdvTxPower(uint8_t instance, bool include);
  // up to 460 bytes; may change while it runs
  bool setPeriodicAdvData(uint8_t instance, const BLEAdvertisingData &data);
  bool setPeriodicAdvData(uint8_t instance, const uint8_t *data, size_t length);
  bool startPeriodicAdv(uint8_t instance);
  bool stopPeriodicAdv(uint8_t instance);

  /* BLE 5: extended scanning (arduino-esp32's BLEScan): reports legacy and
     extended advertisements with their BLE 5 fields. BLE.scan() runs on the
     same scan. */

  using ScanResultHandler = std::function<void(const BLEWchAdvertisedDevice &device)>;
  void onExtendedScanResult(ScanResultHandler handler);
  // on the 1M and/or the Coded PHY; durationMs: 0 = until stopExtendedScan();
  // active: ask for scan responses
  bool startExtendedScan(uint32_t durationMs = 0, bool scan1M = true, bool scanCoded = false, bool active = false);
  bool stopExtendedScan();
  bool isExtendedScanning() const;

  /* periodic sync: receives a periodic advertising train (one at a time) */

  using PeriodicSyncHandler =
    std::function<void(uint16_t syncHandle, uint8_t sid, const String &address, BLEPhy phy, uint16_t interval)>;
  using PeriodicReportHandler =
    std::function<void(uint16_t syncHandle, int8_t rssi, int8_t txPower, const uint8_t *data, size_t length)>;
  using PeriodicLostHandler = std::function<void(uint16_t syncHandle)>;
  void onPeriodicSync(PeriodicSyncHandler handler);
  void onPeriodicReport(PeriodicReportHandler handler);
  // in onPeriodicReport(): the report's data status, as getDataStatus() above
  uint8_t periodicReportDataStatus() const;
  void onPeriodicLost(PeriodicLostHandler handler);
  // scans until the sync is there (onPeriodicSync()); timeoutMs: the sync is
  // lost after that long without a packet
  bool createPeriodicSync(const BLEWchAdvertisedDevice &device, uint16_t skipCount = 0, uint16_t timeoutMs = 10000);
  bool createPeriodicSync(const String &address, uint8_t sid, uint16_t skipCount = 0, uint16_t timeoutMs = 10000,
                          uint8_t addressType = 0);
  bool cancelPeriodicSyncCreate();
  bool terminatePeriodicSync(uint16_t syncHandle);

private:
  int8_t _power = 0;
};

extern BLEWchClass BLEWch;

#endif
