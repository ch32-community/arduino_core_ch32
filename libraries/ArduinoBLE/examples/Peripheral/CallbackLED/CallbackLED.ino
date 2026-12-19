/*
  CallbackLED

  Like the LED example, but with event handlers instead of polling: the handlers
  run from BLE.poll(), which also runs after every loop().

  Board: CH32V208 (the only CH32 with a BLE radio).
*/

#include <ArduinoBLE.h>

#if defined(LED_BUILTIN) && (LED_BUILTIN != PNUM_NOT_DEFINED)
const int ledPin = LED_BUILTIN;
#else
const int ledPin = PA0;
#endif

BLEService ledService("19B10000-E8F2-537E-4F6C-D104768A1214");
BLEByteCharacteristic switchCharacteristic("19B10001-E8F2-537E-4F6C-D104768A1214", BLERead | BLEWrite);

void blePeripheralConnectHandler(BLEDevice central) {
  Serial.print("Connected event, central: ");
  Serial.println(central.address());
}

void blePeripheralDisconnectHandler(BLEDevice central) {
  Serial.print("Disconnected event, central: ");
  Serial.println(central.address());
}

void switchCharacteristicWritten(BLEDevice /* central */, BLECharacteristic /* characteristic */) {
  Serial.print("Characteristic event, written: ");
  if (switchCharacteristic.value()) {
    Serial.println("LED on");
    digitalWrite(ledPin, HIGH);
  } else {
    Serial.println("LED off");
    digitalWrite(ledPin, LOW);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(ledPin, OUTPUT);

  if (!BLE.begin()) {
    Serial.println("starting BLE failed!");
    while (1);
  }

  BLE.setLocalName("CallbackLED");
  BLE.setAdvertisedService(ledService);
  ledService.addCharacteristic(switchCharacteristic);
  BLE.addService(ledService);

  BLE.setEventHandler(BLEConnected, blePeripheralConnectHandler);
  BLE.setEventHandler(BLEDisconnected, blePeripheralDisconnectHandler);
  switchCharacteristic.setEventHandler(BLEWritten, switchCharacteristicWritten);
  switchCharacteristic.setValue(0);

  BLE.advertise();
  Serial.println("Waiting for connections...");
}

void loop() {
  // runs the BLE stack and the event handlers; the core also does this after loop()
  BLE.poll();
}
