/*
  LED

  A BLE peripheral with one service and one characteristic: write 0 or 1 to the
  characteristic from a central (e.g. a phone with nRF Connect or LightBlue) to
  switch an LED. The loop polls the connection, like ArduinoBLE's LED example.

  Board: CH32V208 (the only CH32 with a BLE radio).
*/

#include <ArduinoBLE.h>

// the CH32V208W-R0 evaluation board has no LED on a fixed pin: wire one up and set it here
#if defined(LED_BUILTIN) && (LED_BUILTIN != PNUM_NOT_DEFINED)
const int ledPin = LED_BUILTIN;
#else
const int ledPin = PA0;
#endif

BLEService ledService("19B10000-E8F2-537E-4F6C-D104768A1214");

// read and write by the central
BLEByteCharacteristic switchCharacteristic("19B10001-E8F2-537E-4F6C-D104768A1214", BLERead | BLEWrite);

void setup() {
  Serial.begin(115200);
  pinMode(ledPin, OUTPUT);

  if (!BLE.begin()) {
    Serial.println("starting BLE failed!");
    while (1);
  }

  BLE.setLocalName("LED");
  BLE.setAdvertisedService(ledService);

  ledService.addCharacteristic(switchCharacteristic);
  BLE.addService(ledService);

  switchCharacteristic.writeValue(0);

  BLE.advertise();

  Serial.print("BLE LED peripheral, address ");
  Serial.println(BLE.address());
}

void loop() {
  BLEDevice central = BLE.central();

  if (central) {
    Serial.print("Connected to central: ");
    Serial.println(central.address());

    while (central.connected()) {
      if (switchCharacteristic.written()) {
        if (switchCharacteristic.value()) {
          Serial.println("LED on");
          digitalWrite(ledPin, HIGH);
        } else {
          Serial.println("LED off");
          digitalWrite(ledPin, LOW);
        }
      }
    }

    Serial.print("Disconnected from central: ");
    Serial.println(central.address());
  }
}
