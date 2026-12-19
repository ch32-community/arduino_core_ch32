/*
  BatteryMonitor

  The standard Battery Service (0x180F) with the Battery Level characteristic
  (0x2A19): the level comes from an analog input and is sent as a notification
  when it changes. Phones and nRF Connect show it as a battery level.

  Board: CH32V208 (the only CH32 with a BLE radio).
*/

#include <ArduinoBLE.h>

const int batteryPin = A0;

BLEService batteryService("180F");
BLEUnsignedCharCharacteristic batteryLevelChar("2A19", BLERead | BLENotify);

int oldBatteryLevel = 0;
unsigned long previousMillis = 0;

void updateBatteryLevel() {
  // 12 bit ADC: 0..4095 to 0..100 %
  int battery = analogRead(batteryPin);
  int batteryLevel = map(battery, 0, 4095, 0, 100);

  if (batteryLevel != oldBatteryLevel) {
    Serial.print("Battery level % is now: ");
    Serial.println(batteryLevel);
    batteryLevelChar.writeValue(batteryLevel);  // notifies a subscribed central
    oldBatteryLevel = batteryLevel;
  }
}

void setup() {
  Serial.begin(115200);
  analogReadResolution(12);

  if (!BLE.begin()) {
    Serial.println("starting BLE failed!");
    while (1);
  }

  BLE.setLocalName("BatteryMonitor");
  BLE.setAdvertisedService(batteryService);
  batteryService.addCharacteristic(batteryLevelChar);
  BLE.addService(batteryService);
  batteryLevelChar.writeValue(oldBatteryLevel);

  BLE.advertise();
  Serial.println("Bluetooth device active, waiting for connections...");
}

void loop() {
  BLEDevice central = BLE.central();

  if (central) {
    Serial.print("Connected to central: ");
    Serial.println(central.address());

    while (central.connected()) {
      if (millis() - previousMillis >= 200) {
        previousMillis = millis();
        updateBatteryLevel();
      }
    }

    Serial.print("Disconnected from central: ");
    Serial.println(central.address());
  }
}
