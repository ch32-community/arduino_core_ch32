/*
 * BLE5 Extended Scanning + Periodic Sync Example -- ArduinoBLE + BLEWch
 *
 * arduino-esp32's BLE5Scan example on WCH's BLE stack (CH32V208).
 * Demonstrates BLE 5.0 extended scanning and periodic advertising
 * synchronization (scanner/observer side).
 *
 * 1. Scans for a periodic advertiser named "CH32-Periodic"
 * 2. Once found, creates a periodic sync to receive data
 * 3. Prints received periodic advertising payloads
 *
 * Pair with the BLE5PeriodicAdv example on another board.
 *
 * Licensed under the Apache License, Version 2.0
 */

#include <ArduinoBLE.h>
#include <utility/wch/BLEWch.h>

// the name of the periodic advertiser
static const char TARGET_NAME[] = "CH32-Periodic";

void onSyncEstablished(uint16_t syncHandle, uint8_t sid, const String & /*addr*/, BLEPhy /*phy*/, uint16_t interval) {
  Serial.printf("Periodic sync established! handle=%d, SID=%d, interval=%d\n", syncHandle, sid, interval);
}

void onSyncReport(uint16_t /*syncHandle*/, int8_t rssi, int8_t /*txPower*/, const uint8_t *data, size_t len) {
  Serial.printf("Periodic data (RSSI %d): %.*s\n", rssi, (int)len, data);
}

void onSyncLost(uint16_t syncHandle) {
  Serial.printf("Periodic sync lost! handle=%d\n", syncHandle);
}

BLEWchAdvertisedDevice target;
bool found = false;

void setup() {
  Serial.begin(115200);
  if (!BLE.begin()) {
    Serial.println("BLE init failed!");
    while (true) {
      delay(1000);
    }
  }

  BLEWch.onPeriodicSync(onSyncEstablished);
  BLEWch.onPeriodicReport(onSyncReport);
  BLEWch.onPeriodicLost(onSyncLost);

  BLEWch.onExtendedScanResult([](const BLEWchAdvertisedDevice &dev) {
    if (!found && dev.getName() == TARGET_NAME && dev.getPeriodicInterval() > 0) {
      target = dev;
      found = true;
      BLEWch.stopExtendedScan();
    }
  });

  // scan for 5 s, active (scan responses)
  BLEWch.startExtendedScan(5000, true, false, true);
  while (BLEWch.isExtendedScanning()) {
    BLE.poll();
  }

  if (found) {
    BLEWch.createPeriodicSync(target, 0, 10000);
    Serial.println("Waiting for periodic sync...");
  } else {
    Serial.println("Periodic advertiser not found");
  }
}

void loop() {
  delay(100);
}
