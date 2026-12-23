/*
 * BLE5 Periodic Advertising Example -- ArduinoBLE + BLEWch
 *
 * arduino-esp32's BLE5PeriodicAdv example on WCH's BLE stack (CH32V208).
 * Broadcasts data at fixed intervals without connections, using BLE 5.0
 * periodic advertising on top of extended advertising.
 *
 * Pair with the BLE5Scan example on another board.
 *
 * Licensed under the Apache License, Version 2.0
 */

#include <ArduinoBLE.h>
#include <utility/wch/BLEWch.h>

// The stack has one advertising set: instance 0.
static const uint8_t ADV_INSTANCE = 0;

void setup() {
  Serial.begin(115200);
  if (!BLE.begin()) {
    Serial.println("BLE init failed!");
    while (true) {
      delay(1000);
    }
  }

  // Extended advertising (non-connectable is required for periodic)
  BLEWch.setExtType(ADV_INSTANCE, BLEAdvType::NonConnectable);
  BLEWch.setExtPhy(ADV_INSTANCE, BLEPhy::PHY_1M, BLEPhy::PHY_1M);
  BLEWch.setExtSID(ADV_INSTANCE, 1);  // Scanner uses SID to sync with periodic advertising

  BLEAdvertisingData extData;
  extData.setLocalName("CH32-Periodic");
  BLEWch.setExtAdvertisementData(ADV_INSTANCE, extData);

  // Periodic advertising: broadcasts data at fixed intervals without connections.
  // Interval is in 1.25 ms units: 24 * 1.25 ms = 30 ms
  BLEWch.setPeriodicAdvInterval(ADV_INSTANCE, 24, 24);

  if (!BLEWch.startExtended(ADV_INSTANCE)) {
    Serial.println("Extended advertising did not start");
    while (true) {
      delay(1000);
    }
  }
  if (!BLEWch.startPeriodicAdv(ADV_INSTANCE)) {
    Serial.println("Periodic advertising did not start");
    while (true) {
      delay(1000);
    }
  }
  Serial.println("Periodic advertising started");
}

uint32_t counter = 0;
void loop() {
  String payload = "Count:" + String(counter++);
  BLEWch.setPeriodicAdvData(ADV_INSTANCE, (const uint8_t *)payload.c_str(), payload.length());
  delay(1000);
}
