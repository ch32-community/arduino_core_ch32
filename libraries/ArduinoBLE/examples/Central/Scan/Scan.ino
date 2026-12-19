/*
  Scan

  Scans for BLE peripherals and prints the address, name, advertised
  services and RSSI of each one, once per device.
*/

#include <ArduinoBLE.h>

void setup() {
  Serial.begin(115200);
  while (!Serial);

  if (!BLE.begin()) {
    Serial.println("starting Bluetooth failed");
    while (1);
  }

  Serial.println("BLE central scan");
  BLE.scan();
}

void loop() {
  BLEDevice peripheral = BLE.available();

  if (peripheral) {
    Serial.print("Found ");
    Serial.print(peripheral.address());

    if (peripheral.hasLocalName()) {
      Serial.print(" '");
      Serial.print(peripheral.localName());
      Serial.print("'");
    }

    for (int i = 0; i < peripheral.advertisedServiceUuidCount(); i++) {
      Serial.print(" service ");
      Serial.print(peripheral.advertisedServiceUuid(i));
    }

    Serial.print(" RSSI ");
    Serial.println(peripheral.rssi());
  }
}
