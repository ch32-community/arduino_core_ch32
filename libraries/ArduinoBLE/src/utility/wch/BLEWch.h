/*
  ArduinoBLE on WCH's BLE stack: what the WCH chips can do beyond ArduinoBLE's
  API. The names follow arduino-esp32's BLE library where it has the same
  function (BLE.setPower(), BLESecurity::setStaticPassKey(), ...).

    #include <ArduinoBLE.h>
    #include <utility/wch/BLEWch.h>

    BLEWch.setPower(7);
    BLEWch.setStaticPassKey(123456);
*/

#ifndef _BLE_WCH_H_
#define _BLE_WCH_H_

#include <ArduinoBLE.h>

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

private:
  int8_t _power = 0;
};

extern BLEWchClass BLEWch;

#endif
