/*
  ArduinoBLE on WCH's BLE stack: BLEWch.h
*/

#include "utility/wch/BLEChipWch.h"

#if defined(ARDUINOBLE_WCH)

#include "utility/wch/BLEWch.h"  // first: <functional> (BLEWch.h)

#include <stdlib.h>

#include "utility/ATT.h"
#include "utility/wch/BLEStackWch.h"

BLEWchClass BLEWch;

bool BLEWchClass::isInitialized() const {
  return bleHciBegunState();
}

void BLEWchClass::setPower(int8_t txPowerDbm) {
  _power = bleStackSetTxPower(txPowerDbm);
}

int8_t BLEWchClass::getPower() const {
  return _power;
}

void BLEWchClass::setStaticPassKey(uint32_t passkey) {
  bleStackSetPasskey(true, passkey);
}

void BLEWchClass::setRandomPassKey() {
  bleStackSetPasskey(false, 0);
}

uint32_t BLEWchClass::getPassKey() const {
  return bleStackPasskey();
}

bool BLEWchClass::deleteAllBonds() {
  return bleStackDeleteAllBonds();
}

// a BLEDevice of an address, to compare with
class BLEWchDevice : public BLEDevice {
public:
  BLEWchDevice(uint8_t addressType, uint8_t address[6]) : BLEDevice(addressType, address) {}
};

uint16_t BLEWchClass::getMTU(const BLEDevice &peer) const {
  // BLEDevice gives its address only as text, most significant byte first
  String text = const_cast<BLEDevice &>(peer).address();
  if (text.length() != 17) {
    return 0;
  }
  uint8_t address[6];
  for (int i = 0; i < 6; i++) {
    address[5 - i] = (uint8_t)strtoul(text.substring(i * 3, i * 3 + 2).c_str(), NULL, 16);
  }
  for (uint8_t type = 0; type <= 1; type++) {  // public, random
    uint16_t handle = ATT.connectionHandle(type, address);
    if (handle != 0xffff && BLEWchDevice(type, address) == peer) {
      // ATT keeps a peer until HCI.poll() reports the disconnection
      uint16_t handles[4];
      int n = bleHciConnections(handles, 4);
      for (int i = 0; i < n; i++) {
        if (handles[i] == handle) {
          return ATT.mtu(handle);
        }
      }
      return 0;
    }
  }
  return 0;
}

uint16_t BLEWchClass::getMinMTU() const {
  uint16_t handles[4];
  int n = bleHciConnections(handles, 4);
  uint16_t smallest = 0;
  for (int i = 0; i < n; i++) {
    uint16_t mtu = ATT.mtu(handles[i]);
    if (mtu != 0 && (smallest == 0 || mtu < smallest)) {
      smallest = mtu;
    }
  }
  return smallest;
}

#endif
