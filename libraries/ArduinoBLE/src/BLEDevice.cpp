/*
  ArduinoBLE for the CH32V208: BLEDevice, a remote device
*/

#if defined(CH32V20x_D8W)

#include "BLELocalDevice.h"
#include "BLEUuid.h"
#include "local/BLEStack.h"
#include "remote/BLERemoteAttribute.h"

// AD types (Bluetooth Assigned Numbers, 2.3)
#define AD_INCOMPLETE_16 0x02
#define AD_COMPLETE_16 0x03
#define AD_INCOMPLETE_32 0x04
#define AD_COMPLETE_32 0x05
#define AD_INCOMPLETE_128 0x06
#define AD_COMPLETE_128 0x07
#define AD_SHORT_NAME 0x08
#define AD_COMPLETE_NAME 0x09
#define AD_MANUFACTURER 0xFF

BLEDevice::BLEDevice()
  : _addressType(0), _advertisementType(0), _rssi(127), _advertisementLength(-1), _scanResponseLength(-1) {
  memset(_address, 0, sizeof(_address));
}

BLEDevice::BLEDevice(uint8_t addressType, const uint8_t address[6]) : BLEDevice() {
  _addressType = addressType;
  memcpy(_address, address, sizeof(_address));
}

void BLEDevice::setAdvertisement(uint8_t reportType, const uint8_t data[], int length, int8_t rssi) {
  if (length > (int)sizeof(_advertisement)) {
    length = sizeof(_advertisement);
  }
  memcpy(_advertisement, data, length);
  _advertisementLength = length;
  _advertisementType = reportType;
  _rssi = rssi;
}

void BLEDevice::setScanResponse(const uint8_t data[], int length, int8_t rssi) {
  if (length > (int)sizeof(_scanResponse)) {
    length = sizeof(_scanResponse);
  }
  memcpy(_scanResponse, data, length);
  _scanResponseLength = length;
  _rssi = rssi;
}

int BLEDevice::findField(uint8_t type, int index, const uint8_t **data) const {
  const uint8_t *blocks[2] = {_advertisement, _scanResponse};
  int lengths[2] = {_advertisementLength, _scanResponseLength};
  for (int b = 0; b < 2; b++) {
    const uint8_t *p = blocks[b];
    int length = lengths[b];
    int i = 0;
    while (i + 1 < length) {
      int fieldLength = p[i];
      if (fieldLength == 0 || i + 1 + fieldLength > length) {
        break;
      }
      if (p[i + 1] == type && index-- == 0) {
        *data = &p[i + 2];
        return fieldLength - 1;
      }
      i += 1 + fieldLength;
    }
  }
  return -1;
}

uint16_t BLEDevice::connHandle() const {
  return *this ? bleStackConnection(_address) : BLE_NO_CONNECTION;
}

void BLEDevice::poll() {
  BLE.poll();
}

void BLEDevice::poll(unsigned long timeout) {
  BLE.poll(timeout);
}

bool BLEDevice::connected() const {
  BLE.poll();
  return connHandle() != BLE_NO_CONNECTION;
}

bool BLEDevice::disconnect() {
  uint16_t handle = connHandle();
  return handle != BLE_NO_CONNECTION && bleStackDisconnect(handle);
}

String BLEDevice::address() const {
  return bleStackFormatAddress(_address);
}

bool BLEDevice::hasLocalName() const {
  const uint8_t *data;
  return findField(AD_COMPLETE_NAME, 0, &data) >= 0 || findField(AD_SHORT_NAME, 0, &data) >= 0;
}

String BLEDevice::localName() const {
  const uint8_t *data;
  int length = findField(AD_COMPLETE_NAME, 0, &data);
  if (length < 0) {
    length = findField(AD_SHORT_NAME, 0, &data);
  }
  String name;
  for (int i = 0; i < length; i++) {
    name += (char)data[i];
  }
  return name;
}

int BLEDevice::advertisedServiceUuidCount() const {
  char str[37];
  int count = 0;
  while (advertisedUuid(count, str)) {
    count++;
  }
  return count;
}

bool BLEDevice::hasAdvertisedServiceUuid() const {
  return hasAdvertisedServiceUuid(0);
}

bool BLEDevice::hasAdvertisedServiceUuid(int index) const {
  char str[37];
  return advertisedUuid(index, str);
}

String BLEDevice::advertisedServiceUuid() const {
  return advertisedServiceUuid(0);
}

String BLEDevice::advertisedServiceUuid(int index) const {
  char str[37];
  return advertisedUuid(index, str) ? String(str) : String("");
}

bool BLEDevice::hasAdvertisementData() const {
  return advertisementDataLength() > 0;
}

int BLEDevice::advertisementDataLength() const {
  return (_advertisementLength > 0 ? _advertisementLength : 0) + (_scanResponseLength > 0 ? _scanResponseLength : 0);
}

int BLEDevice::advertisementData(uint8_t value[], int length) const {
  // the advertisement, followed by the scan response, like ArduinoBLE
  int n = 0;
  for (int i = 0; i < _advertisementLength && n < length; i++) {
    value[n++] = _advertisement[i];
  }
  for (int i = 0; i < _scanResponseLength && n < length; i++) {
    value[n++] = _scanResponse[i];
  }
  return n;
}

bool BLEDevice::hasManufacturerData() const {
  return manufacturerDataLength() > 0;
}

int BLEDevice::manufacturerDataLength() const {
  const uint8_t *data;
  int length = findField(AD_MANUFACTURER, 0, &data);
  return length > 0 ? length : 0;
}

int BLEDevice::manufacturerData(uint8_t value[], int length) const {
  const uint8_t *data;
  int n = findField(AD_MANUFACTURER, 0, &data);
  if (n <= 0) {
    return 0;
  }
  if (n > length) {
    n = length;
  }
  memcpy(value, data, n);
  return n;
}

int BLEDevice::rssi() {
  uint16_t handle = connHandle();
  if (handle != BLE_NO_CONNECTION) {
    return bleStackRssi(handle);
  }
  return _advertisementLength >= 0 ? _rssi : 127;
}

bool BLEDevice::connect() {
  return *this && bleCentralConnect(*this);
}

bool BLEDevice::discoverAttributes() {
  uint16_t handle = connHandle();
  return handle != BLE_NO_CONNECTION && handle == bleCentralConnection() && bleCentralDiscover(handle, NULL);
}

bool BLEDevice::discoverService(const char *serviceUuid) {
  uint16_t handle = connHandle();
  return handle != BLE_NO_CONNECTION && handle == bleCentralConnection() &&
         bleCentralDiscover(handle, serviceUuid);
}

BLEDevice::operator bool() const {
  static const uint8_t zeros[6] = {0};
  return memcmp(_address, zeros, sizeof(zeros)) != 0;
}

bool BLEDevice::operator==(const BLEDevice &rhs) const {
  return _addressType == rhs._addressType && memcmp(_address, rhs._address, sizeof(_address)) == 0;
}

bool BLEDevice::operator!=(const BLEDevice &rhs) const {
  return !(*this == rhs);
}

String BLEDevice::deviceName() {
  BLECharacteristic c = characteristic("2a00");
  String name;
  if (c && c.read()) {
    for (int i = 0; i < c.valueLength(); i++) {
      name += (char)c.value()[i];
    }
  }
  return name;
}

int BLEDevice::appearance() {
  BLECharacteristic c = characteristic("2a01");
  if (c && c.read() && c.valueLength() >= 2) {
    return c.value()[0] | (c.value()[1] << 8);
  }
  return 0;
}

/* the attribute database of a connected peripheral */

// the services, characteristics of the central connection to this device
static uint16_t bleDatabase(const BLEDevice &device) {
  uint16_t handle = bleCentralConnection();
  if (handle == BLE_NO_CONNECTION || handle != bleStackConnection(device.addressData())) {
    return BLE_NO_CONNECTION;
  }
  return handle;
}

int BLEDevice::serviceCount() const {
  uint16_t handle = bleDatabase(*this);
  return handle == BLE_NO_CONNECTION ? 0 : bleCentralServiceCount(handle);
}

bool BLEDevice::hasService(const char *uuid) const {
  return hasService(uuid, 0);
}

bool BLEDevice::hasService(const char *uuid, int index) const {
  return (bool)service(uuid, index);
}

BLEService BLEDevice::service(int index) const {
  uint16_t handle = bleDatabase(*this);
  if (handle == BLE_NO_CONNECTION || index < 0) {
    return BLEService();
  }
  BLERemoteService *s = bleCentralService(handle, index);
  return s ? BLEService(s) : BLEService();
}

BLEService BLEDevice::service(const char *uuid) const {
  return service(uuid, 0);
}

BLEService BLEDevice::service(const char *uuid, int index) const {
  uint16_t handle = bleDatabase(*this);
  if (handle == BLE_NO_CONNECTION) {
    return BLEService();
  }
  for (unsigned int i = 0; i < bleCentralServiceCount(handle); i++) {
    BLERemoteService *s = bleCentralService(handle, i);
    if (s->hasUuid(uuid) && index-- == 0) {
      return BLEService(s);
    }
  }
  return BLEService();
}

int BLEDevice::characteristicCount() const {
  uint16_t handle = bleDatabase(*this);
  int count = 0;
  if (handle != BLE_NO_CONNECTION) {
    for (unsigned int i = 0; i < bleCentralServiceCount(handle); i++) {
      count += bleCentralService(handle, i)->characteristicCount();
    }
  }
  return count;
}

bool BLEDevice::hasCharacteristic(const char *uuid) const {
  return hasCharacteristic(uuid, 0);
}

bool BLEDevice::hasCharacteristic(const char *uuid, int index) const {
  return (bool)characteristic(uuid, index);
}

BLECharacteristic BLEDevice::characteristic(int index) const {
  uint16_t handle = bleDatabase(*this);
  if (handle == BLE_NO_CONNECTION || index < 0) {
    return BLECharacteristic();
  }
  for (unsigned int i = 0; i < bleCentralServiceCount(handle); i++) {
    BLERemoteService *s = bleCentralService(handle, i);
    if (index < (int)s->characteristicCount()) {
      return BLECharacteristic(s->characteristic(index));
    }
    index -= s->characteristicCount();
  }
  return BLECharacteristic();
}

BLECharacteristic BLEDevice::characteristic(const char *uuid) const {
  return characteristic(uuid, 0);
}

BLECharacteristic BLEDevice::characteristic(const char *uuid, int index) const {
  uint16_t handle = bleDatabase(*this);
  if (handle == BLE_NO_CONNECTION) {
    return BLECharacteristic();
  }
  for (unsigned int i = 0; i < bleCentralServiceCount(handle); i++) {
    BLERemoteService *s = bleCentralService(handle, i);
    for (unsigned int j = 0; j < s->characteristicCount(); j++) {
      BLERemoteCharacteristic *c = s->characteristic(j);
      if (c->hasUuid(uuid) && index-- == 0) {
        return BLECharacteristic(c);
      }
    }
  }
  return BLECharacteristic();
}

/* advertised service UUIDs */

bool BLEDevice::advertisedUuid(int index, char str[37]) const {
  static const struct {
    uint8_t type, size;
  } kinds[] = {
    {AD_INCOMPLETE_16, 2}, {AD_COMPLETE_16, 2}, {AD_INCOMPLETE_32, 4},
    {AD_COMPLETE_32, 4},   {AD_INCOMPLETE_128, 16}, {AD_COMPLETE_128, 16},
  };
  for (unsigned int k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
    const uint8_t *data;
    int length;
    for (int field = 0; (length = findField(kinds[k].type, field, &data)) >= 0; field++) {
      int count = length / kinds[k].size;
      if (index >= count) {
        index -= count;
        continue;
      }
      const uint8_t *uuid = data + index * kinds[k].size;
      if (kinds[k].size == 4) {
        static const char hex[] = "0123456789abcdef";
        for (int b = 0; b < 4; b++) {
          str[b * 2] = hex[uuid[3 - b] >> 4];
          str[b * 2 + 1] = hex[uuid[3 - b] & 0x0f];
        }
        str[8] = '\0';
      } else {
        BLEUuid::toString(uuid, kinds[k].size, str);
      }
      return true;
    }
  }
  return false;
}

#endif  // CH32V20x_D8W
