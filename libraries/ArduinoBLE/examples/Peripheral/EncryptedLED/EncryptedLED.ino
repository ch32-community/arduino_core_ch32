/*
  Encrypted LED

  Like the LED example, but the switch characteristic can only be read and
  written over an encrypted connection: the central has to pair first. With
  BLEAuthentication instead of BLEEncryption it has to pair with a passkey,
  which this sketch prints on the serial port (setDisplayCode()). The bond is
  kept in flash, so a bonded central doesn't pair again.

  Windows and phones ask to pair when they get "insufficient authentication",
  or pair from their Bluetooth settings.
*/

#include <ArduinoBLE.h>

BLEService ledService("19B10000-E8F2-537E-4F6C-D104768A1214");
BLEByteCharacteristic switchCharacteristic("19B10001-E8F2-537E-4F6C-D104768A1214",
                                           BLERead | BLEWrite | BLEAuthentication);

const int ledPin = LED_BUILTIN;

void displayCode(uint32_t code) {
  Serial.print("Passkey for pairing: ");
  if (code < 100000) Serial.print('0');
  if (code < 10000) Serial.print('0');
  if (code < 1000) Serial.print('0');
  if (code < 100) Serial.print('0');
  if (code < 10) Serial.print('0');
  Serial.println(code);
}

void setup() {
  Serial.begin(115200);
  while (!Serial);

  pinMode(ledPin, OUTPUT);

  if (!BLE.begin()) {
    Serial.println("starting Bluetooth failed");
    while (1);
  }

  BLE.setPairable(YES);
  BLE.setDisplayCode(displayCode);

  BLE.setLocalName("Encrypted LED");
  BLE.setAdvertisedService(ledService);
  ledService.addCharacteristic(switchCharacteristic);
  BLE.addService(ledService);
  switchCharacteristic.writeValue(0);

  BLE.advertise();
  Serial.println("BLE Encrypted LED peripheral");
}

void loop() {
  BLEDevice central = BLE.central();

  if (central) {
    Serial.print("Connected to central: ");
    Serial.println(central.address());

    bool paired = false;
    while (central.connected()) {
      if (BLE.paired() && !paired) {
        paired = true;
        Serial.println("Paired");
      }
      if (switchCharacteristic.written()) {
        digitalWrite(ledPin, switchCharacteristic.value() ? HIGH : LOW);
      }
    }

    Serial.print("Disconnected from central: ");
    Serial.println(central.address());
  }
}
