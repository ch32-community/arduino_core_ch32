/*
 * BLE5 Extended Advertising Example -- ArduinoBLE + BLEWch
 *
 * arduino-esp32's BLE5Advertising example on WCH's BLE stack (CH32V208).
 * Creates a GATT server and starts extended advertising on the 2M PHY.
 * Extended advertising supports larger payloads and secondary PHYs
 * introduced in Bluetooth 5.0.
 *
 * Test with nRF Connect (BLE5-capable phone):
 * 1. Enable "Extended" in the scanner settings
 * 2. Look for "CH32-BLE5-Extended"
 * 3. Connect and explore the service
 *
 * Licensed under the Apache License, Version 2.0
 */

#include <ArduinoBLE.h>
#include <utility/wch/BLEWch.h>

// The stack has one advertising set: instance 0.
static const uint8_t ADV_INSTANCE = 0;

// Short 16-bit UUIDs (custom, for demo purposes only -- use 128-bit UUIDs in production)
BLEService svc("ABCD");
BLEStringCharacteristic chr("1234", BLERead, 20);

void setup() {
  Serial.begin(115200);
  if (!BLE.begin()) {
    Serial.println("BLE init failed!");
    while (true) {
      delay(1000);
    }
  }
  BLE.setDeviceName("BLE5-Server");

  svc.addCharacteristic(chr);
  BLE.addService(svc);
  chr.writeValue("Hello BLE5");

  BLE.setEventHandler(BLEConnected, [](BLEDevice central) {
    Serial.printf("BLE5 client connected: %s\n", central.address().c_str());
  });

  // Extended advertising configuration
  BLEWch.setExtType(ADV_INSTANCE, BLEAdvType::ConnectableScannable);  // Allow connections
  BLEWch.setExtPhy(ADV_INSTANCE, BLEPhy::PHY_1M, BLEPhy::PHY_2M);     // 1M primary, 2M secondary (faster)
  BLEWch.setExtSID(ADV_INSTANCE, 1);                                  // Advertising Set Identifier

  BLEAdvertisingData data;
  data.setFlags(BLEFlagsGeneralDiscoverable | BLEFlagsBREDRNotSupported);
  data.setLocalName("CH32-BLE5-Extended");
  data.setAdvertisedService(svc);
  BLEWch.setExtAdvertisementData(ADV_INSTANCE, data);

  if (!BLEWch.startExtended(ADV_INSTANCE)) {
    Serial.println("Extended advertising did not start");
    while (true) {
      delay(1000);
    }
  }
  Serial.println("Extended advertising started on 2M PHY");
}

void loop() {
  delay(1000);
}
