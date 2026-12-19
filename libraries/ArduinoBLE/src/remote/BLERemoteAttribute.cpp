/*
  ArduinoBLE for the CH32V208: attributes of a peripheral, for the central role
*/

#include "BLERemoteAttribute.h"
#include "BLEClient.h"
#include "BLEUuid.h"

/* BLERemoteAttribute */

BLERemoteAttribute::BLERemoteAttribute(const uint8_t *uuid, uint8_t uuidLength, uint16_t connHandle)
  : _uuidLength(uuidLength <= 16 ? uuidLength : 16), _refCount(0), _connHandle(connHandle) {
  memset(_uuid, 0, sizeof(_uuid));
  memcpy(_uuid, uuid, _uuidLength);
  BLEUuid::toString(_uuid, _uuidLength, _uuidStr);
}

bool BLERemoteAttribute::hasUuid(const char *uuid) const {
  BLEUuid wanted(uuid);
  return wanted.equals(_uuid, _uuidLength);
}

/* BLERemoteValue */

bool BLERemoteValue::set(const uint8_t *value, int length) {
  if (length < 0) {
    length = 0;
  }
  if (length > 0) {
    uint8_t *buffer = (uint8_t *)realloc(_value, length);
    if (buffer == NULL) {
      return false;
    }
    _value = buffer;
    if (value != NULL) {
      memcpy(_value, value, length);
    }
  }
  _length = length;
  return true;
}

/* BLERemoteDescriptor */

BLERemoteDescriptor::BLERemoteDescriptor(const uint8_t *uuid, uint8_t uuidLength, uint16_t connHandle,
                                         uint16_t handle)
  : BLERemoteAttribute(uuid, uuidLength, connHandle), _handle(handle) {}

bool BLERemoteDescriptor::read() {
  return bleClientRead(_connHandle, _handle, _value);
}

bool BLERemoteDescriptor::writeValue(const uint8_t value[], int length) {
  if (!bleClientWrite(_connHandle, _handle, value, length, true)) {
    return false;
  }
  _value.set(value, length);
  return true;
}

/* BLERemoteCharacteristic */

BLERemoteCharacteristic::BLERemoteCharacteristic(const uint8_t *uuid, uint8_t uuidLength, uint16_t connHandle,
                                                 uint8_t properties, uint16_t valueHandle)
  : BLERemoteAttribute(uuid, uuidLength, connHandle), endHandle(valueHandle), _properties(properties),
    _valueHandle(valueHandle), _valueUpdated(false), _updatedValueRead(true), _updatedHandler(NULL) {}

BLERemoteCharacteristic::~BLERemoteCharacteristic() {
  for (unsigned int i = 0; i < _descriptors.size(); i++) {
    bleRemoteRelease(_descriptors.get(i));
  }
}

bool BLERemoteCharacteristic::read() {
  return bleClientRead(_connHandle, _valueHandle, _value);
}

int BLERemoteCharacteristic::writeValue(const uint8_t value[], int length, bool withResponse) {
  if (length < 0) {
    return 0;
  }
  bool ok;
  if ((_properties & BLEWrite) && (withResponse || !(_properties & BLEWriteWithoutResponse))) {
    ok = bleClientWrite(_connHandle, _valueHandle, value, length, true);
  } else if (_properties & BLEWriteWithoutResponse) {
    // a Write Command carries one packet at most, like in ArduinoBLE
    int max = bleClientMaxValueLength(_connHandle);
    if (length > max) {
      length = max;
    }
    ok = bleClientWrite(_connHandle, _valueHandle, value, length, false);
  } else {
    return 0;
  }
  if (!ok) {
    return 0;
  }
  _value.set(value, length);
  return 1;
}

bool BLERemoteCharacteristic::writeCccd(uint16_t value) {
  uint8_t bytes[2] = {(uint8_t)(value & 0xff), (uint8_t)(value >> 8)};
  for (unsigned int i = 0; i < _descriptors.size(); i++) {
    BLERemoteDescriptor *d = _descriptors.get(i);
    if (d->hasUuid("2902")) {
      return d->writeValue(bytes, sizeof(bytes));
    }
  }
  if (_properties & (BLENotify | BLEIndicate)) {
    // no CCCD discovered (discoverAttributes() not called?): it usually follows the value
    return bleClientWrite(_connHandle, _valueHandle + 1, bytes, sizeof(bytes), true);
  }
  return false;
}

bool BLERemoteCharacteristic::valueUpdated() {
  bleClientConnected(_connHandle);  // runs the stack, like ArduinoBLE
  bool result = _valueUpdated;
  _valueUpdated = false;
  return result;
}

bool BLERemoteCharacteristic::updatedValueRead() {
  bool result = _updatedValueRead;
  _updatedValueRead = true;
  return result;
}

void BLERemoteCharacteristic::setEventHandler(int event, BLECharacteristicEventHandler handler) {
  if (event == BLEUpdated) {
    _updatedHandler = handler;
  }
}

void BLERemoteCharacteristic::addDescriptor(BLERemoteDescriptor *descriptor) {
  if (_descriptors.add(descriptor)) {
    descriptor->retain();
  }
}

void BLERemoteCharacteristic::valueFromPeripheral(const BLEDevice &peripheral, const uint8_t value[],
                                                  int length) {
  if (!_value.set(value, length)) {
    return;
  }
  _valueUpdated = true;
  _updatedValueRead = false;
  if (_updatedHandler != NULL) {
    _updatedHandler(peripheral, BLECharacteristic(this));
  }
}

void BLERemoteCharacteristic::disconnect() {
  BLERemoteAttribute::disconnect();
  for (unsigned int i = 0; i < _descriptors.size(); i++) {
    _descriptors.get(i)->disconnect();
  }
}

/* BLERemoteService */

BLERemoteService::BLERemoteService(const uint8_t *uuid, uint8_t uuidLength, uint16_t connHandle,
                                   uint16_t startHandle, uint16_t endHandle)
  : BLERemoteAttribute(uuid, uuidLength, connHandle), _startHandle(startHandle), _endHandle(endHandle) {}

BLERemoteService::~BLERemoteService() {
  for (unsigned int i = 0; i < _characteristics.size(); i++) {
    bleRemoteRelease(_characteristics.get(i));
  }
}

void BLERemoteService::addCharacteristic(BLERemoteCharacteristic *characteristic) {
  if (_characteristics.add(characteristic)) {
    characteristic->retain();
  }
}

void BLERemoteService::disconnect() {
  BLERemoteAttribute::disconnect();
  for (unsigned int i = 0; i < _characteristics.size(); i++) {
    _characteristics.get(i)->disconnect();
  }
}
