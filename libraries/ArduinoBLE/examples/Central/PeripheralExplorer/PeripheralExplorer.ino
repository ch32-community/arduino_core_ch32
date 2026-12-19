/*
  Peripheral Explorer

  Scans for a peripheral with the local name below, connects to it,
  discovers its services, characteristics and descriptors, and prints them
  with their values where they can be read.
*/

#include <ArduinoBLE.h>

const char *name = "LED";  // the Peripheral/LED example advertises this name

void printData(const unsigned char data[], int length) {
  for (int i = 0; i < length; i++) {
    if (data[i] < 16) Serial.print("0");
    Serial.print(data[i], HEX);
  }
}

void exploreDescriptor(BLEDescriptor descriptor) {
  Serial.print("    descriptor ");
  Serial.print(descriptor.uuid());
  if (descriptor.read()) {
    Serial.print(", value 0x");
    printData(descriptor.value(), descriptor.valueLength());
  }
  Serial.println();
}

void exploreCharacteristic(BLECharacteristic characteristic) {
  Serial.print("  characteristic ");
  Serial.print(characteristic.uuid());
  Serial.print(", properties 0x");
  Serial.print(characteristic.properties(), HEX);
  if (characteristic.canRead() && characteristic.read()) {
    Serial.print(", value 0x");
    printData(characteristic.value(), characteristic.valueLength());
  }
  Serial.println();

  for (int i = 0; i < characteristic.descriptorCount(); i++) {
    exploreDescriptor(characteristic.descriptor(i));
  }
}

void exploreService(BLEService service) {
  Serial.print("Service ");
  Serial.println(service.uuid());
  for (int i = 0; i < service.characteristicCount(); i++) {
    exploreCharacteristic(service.characteristic(i));
  }
}

void explore(BLEDevice peripheral) {
  Serial.println("Connecting ...");
  if (!peripheral.connect()) {
    Serial.println("connecting failed");
    return;
  }

  Serial.println("Discovering attributes ...");
  if (!peripheral.discoverAttributes()) {
    Serial.println("discovery failed");
    peripheral.disconnect();
    return;
  }

  Serial.print("Device name: ");
  Serial.println(peripheral.deviceName());
  Serial.print("Appearance: 0x");
  Serial.println(peripheral.appearance(), HEX);
  Serial.println();

  for (int i = 0; i < peripheral.serviceCount(); i++) {
    exploreService(peripheral.service(i));
  }

  peripheral.disconnect();
  Serial.println("Disconnected");
}

void setup() {
  Serial.begin(115200);
  while (!Serial);

  if (!BLE.begin()) {
    Serial.println("starting Bluetooth failed");
    while (1);
  }

  Serial.print("Scanning for '");
  Serial.print(name);
  Serial.println("' ...");
  BLE.scanForName(name);
}

void loop() {
  BLEDevice peripheral = BLE.available();

  if (peripheral) {
    Serial.print("Found ");
    Serial.print(peripheral.address());
    Serial.print(" RSSI ");
    Serial.println(peripheral.rssi());

    BLE.stopScan();
    explore(peripheral);
    while (1);
  }
}
