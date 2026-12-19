/*
  ArduinoBLE for the CH32V208: BLEService, BLECharacteristic and BLEDescriptor, the
  handles to the attribute objects in local/ (own services) and remote/ (services
  of a peripheral, in the central role)
*/

#include "BLEDevice.h"
#include "local/BLELocalAttribute.h"
#include "remote/BLERemoteAttribute.h"

// helpers for the handle classes: retain the new object, release the old one
template <typename T> static T *bleRetain(T *attribute) {
  if (attribute != NULL) {
    attribute->retain();
  }
  return attribute;
}

template <typename T> static void bleRelease(T *attribute) {
  if (attribute != NULL && attribute->release() == 0) {
    delete attribute;
  }
}

template <typename T> static void bleAssign(T *&mine, T *theirs) {
  T *old = mine;
  mine = bleRetain(theirs);
  bleRelease(old);
}

static int bleCopyValue(const uint8_t *from, int fromLength, uint8_t to[], int length) {
  int n = fromLength < length ? fromLength : length;
  if (n > 0) {
    memcpy(to, from, n);
  }
  return n > 0 ? n : 0;
}

/* BLEDescriptor */

BLEDescriptor::BLEDescriptor() : _local(NULL), _remote(NULL) {}

BLEDescriptor::BLEDescriptor(const char *uuid, const uint8_t value[], int valueSize)
  : _local(bleRetain(new BLELocalDescriptor(uuid, value, valueSize))), _remote(NULL) {}

BLEDescriptor::BLEDescriptor(const char *uuid, const char *value)
  : _local(bleRetain(new BLELocalDescriptor(uuid, (const uint8_t *)value, strlen(value)))), _remote(NULL) {}

BLEDescriptor::BLEDescriptor(const BLEDescriptor &other)
  : _local(bleRetain(other._local)), _remote(bleRetain(other._remote)) {}

BLEDescriptor::BLEDescriptor(BLERemoteDescriptor *remote) : _local(NULL), _remote(bleRetain(remote)) {}

BLEDescriptor::~BLEDescriptor() {
  bleRelease(_local);
  bleRelease(_remote);
}

BLEDescriptor &BLEDescriptor::operator=(const BLEDescriptor &other) {
  if (this != &other) {
    bleAssign(_local, other._local);
    bleAssign(_remote, other._remote);
  }
  return *this;
}

const char *BLEDescriptor::uuid() const {
  if (_local) {
    return _local->uuid();
  }
  return _remote ? _remote->uuid() : "";
}

int BLEDescriptor::valueSize() const {
  if (_local) {
    return _local->valueSize();
  }
  return _remote ? _remote->valueLength() : 0;
}

const uint8_t *BLEDescriptor::value() const {
  if (_local) {
    return _local->value();
  }
  return _remote ? _remote->value() : NULL;
}

int BLEDescriptor::valueLength() const {
  return valueSize();
}

uint8_t BLEDescriptor::operator[](int offset) const {
  if (_local) {
    return (offset >= 0 && offset < _local->valueSize()) ? _local->value()[offset] : 0;
  }
  return _remote ? (*_remote)[offset] : 0;
}

int BLEDescriptor::readValue(uint8_t value[], int length) {
  if (_remote && !_remote->read()) {
    return 0;
  }
  return bleCopyValue(this->value(), valueLength(), value, length);
}

int BLEDescriptor::readValue(void *value, int length) {
  return readValue((uint8_t *)value, length);
}

int BLEDescriptor::readValue(uint8_t &value) {
  value = 0;
  return readValue((uint8_t *)&value, sizeof(value));
}

int BLEDescriptor::readValue(int8_t &value) {
  value = 0;
  return readValue((uint8_t *)&value, sizeof(value));
}

int BLEDescriptor::readValue(uint16_t &value) {
  value = 0;
  return readValue((uint8_t *)&value, sizeof(value));
}

int BLEDescriptor::readValue(int16_t &value) {
  value = 0;
  return readValue((uint8_t *)&value, sizeof(value));
}

int BLEDescriptor::readValue(uint32_t &value) {
  value = 0;
  return readValue((uint8_t *)&value, sizeof(value));
}

int BLEDescriptor::readValue(int32_t &value) {
  value = 0;
  return readValue((uint8_t *)&value, sizeof(value));
}

BLEDescriptor::operator bool() const {
  return _local != NULL || _remote != NULL;
}

bool BLEDescriptor::read() {
  return _remote ? _remote->read() : false;
}

/* BLECharacteristic */

BLECharacteristic::BLECharacteristic() : _local(NULL), _remote(NULL) {}

BLECharacteristic::BLECharacteristic(const char *uuid, uint16_t properties, int valueSize, bool fixedLength)
  : _local(bleRetain(new BLELocalCharacteristic(uuid, properties, valueSize, fixedLength))), _remote(NULL) {}

BLECharacteristic::BLECharacteristic(const char *uuid, uint16_t properties, const char *value)
  : _local(bleRetain(new BLELocalCharacteristic(uuid, properties, value))), _remote(NULL) {}

BLECharacteristic::BLECharacteristic(const BLECharacteristic &other)
  : _local(bleRetain(other._local)), _remote(bleRetain(other._remote)) {}

BLECharacteristic::BLECharacteristic(BLELocalCharacteristic *local) : _local(bleRetain(local)), _remote(NULL) {}

BLECharacteristic::BLECharacteristic(BLERemoteCharacteristic *remote) : _local(NULL), _remote(bleRetain(remote)) {}

BLECharacteristic::~BLECharacteristic() {
  bleRelease(_local);
  bleRelease(_remote);
}

BLECharacteristic &BLECharacteristic::operator=(const BLECharacteristic &other) {
  if (this != &other) {
    bleAssign(_local, other._local);
    bleAssign(_remote, other._remote);
  }
  return *this;
}

const char *BLECharacteristic::uuid() const {
  if (_local) {
    return _local->uuid();
  }
  return _remote ? _remote->uuid() : "";
}

uint8_t BLECharacteristic::properties() const {
  if (_local) {
    return _local->properties();
  }
  return _remote ? _remote->properties() : 0;
}

int BLECharacteristic::valueSize() const {
  if (_local) {
    return _local->valueSize();
  }
  return _remote ? _remote->valueLength() : 0;
}

const uint8_t *BLECharacteristic::value() const {
  if (_local) {
    return _local->value();
  }
  return _remote ? _remote->value() : NULL;
}

int BLECharacteristic::valueLength() const {
  if (_local) {
    return _local->valueLength();
  }
  return _remote ? _remote->valueLength() : 0;
}

uint8_t BLECharacteristic::operator[](int offset) const {
  if (_local) {
    return (offset >= 0 && offset < _local->valueLength()) ? _local->value()[offset] : 0;
  }
  return _remote ? (*_remote)[offset] : 0;
}

int BLECharacteristic::readValue(uint8_t value[], int length) {
  if (_remote) {
    // like ArduinoBLE: read from the peripheral, unless a notification or
    // indication brought a value that wasn't read yet
    if (_remote->updatedValueRead() && canRead() && !read()) {
      return 0;
    }
  }
  return bleCopyValue(this->value(), valueLength(), value, length);
}

int BLECharacteristic::readValue(void *value, int length) {
  return readValue((uint8_t *)value, length);
}

int BLECharacteristic::readValue(uint8_t &value) {
  value = 0;
  return readValue((uint8_t *)&value, sizeof(value));
}

int BLECharacteristic::readValue(int8_t &value) {
  value = 0;
  return readValue((uint8_t *)&value, sizeof(value));
}

int BLECharacteristic::readValue(uint16_t &value) {
  value = 0;
  return readValue((uint8_t *)&value, sizeof(value));
}

int BLECharacteristic::readValue(int16_t &value) {
  value = 0;
  return readValue((uint8_t *)&value, sizeof(value));
}

int BLECharacteristic::readValue(uint32_t &value) {
  value = 0;
  return readValue((uint8_t *)&value, sizeof(value));
}

int BLECharacteristic::readValue(int32_t &value) {
  value = 0;
  return readValue((uint8_t *)&value, sizeof(value));
}

int BLECharacteristic::writeValue(const uint8_t value[], int length, bool withResponse) {
  if (_local) {
    return _local->writeValue(value, length);
  }
  return _remote ? _remote->writeValue(value, length, withResponse) : 0;
}

int BLECharacteristic::writeValue(const void *value, int length, bool withResponse) {
  return writeValue((const uint8_t *)value, length, withResponse);
}

int BLECharacteristic::writeValue(const char *value, bool withResponse) {
  return writeValue((const uint8_t *)value, strlen(value), withResponse);
}

int BLECharacteristic::writeValue(uint8_t value, bool withResponse) {
  return writeValue((const uint8_t *)&value, sizeof(value), withResponse);
}

int BLECharacteristic::writeValue(int8_t value, bool withResponse) {
  return writeValue((const uint8_t *)&value, sizeof(value), withResponse);
}

int BLECharacteristic::writeValue(uint16_t value, bool withResponse) {
  return writeValue((const uint8_t *)&value, sizeof(value), withResponse);
}

int BLECharacteristic::writeValue(int16_t value, bool withResponse) {
  return writeValue((const uint8_t *)&value, sizeof(value), withResponse);
}

int BLECharacteristic::writeValue(uint32_t value, bool withResponse) {
  return writeValue((const uint8_t *)&value, sizeof(value), withResponse);
}

int BLECharacteristic::writeValue(int32_t value, bool withResponse) {
  return writeValue((const uint8_t *)&value, sizeof(value), withResponse);
}

int BLECharacteristic::broadcast() {
  return 0;  // not supported
}

bool BLECharacteristic::written() {
  return _local ? _local->written() : false;
}

bool BLECharacteristic::subscribed() {
  return _local ? _local->subscribed() : false;
}

bool BLECharacteristic::valueUpdated() {
  return _remote ? _remote->valueUpdated() : false;
}

void BLECharacteristic::addDescriptor(BLEDescriptor &descriptor) {
  if (_local && descriptor.local()) {
    _local->addDescriptor(descriptor.local());
  }
}

BLECharacteristic::operator bool() const {
  return _local != NULL || _remote != NULL;
}

void BLECharacteristic::setEventHandler(int event, BLECharacteristicEventHandler eventHandler) {
  if (_local) {
    _local->setEventHandler(event, eventHandler);
  }
  if (_remote) {
    _remote->setEventHandler(event, eventHandler);
  }
}

int BLECharacteristic::descriptorCount() const {
  if (_local) {
    return _local->descriptorCount();
  }
  return _remote ? _remote->descriptorCount() : 0;
}

bool BLECharacteristic::hasDescriptor(const char *uuid) const {
  return hasDescriptor(uuid, 0);
}

bool BLECharacteristic::hasDescriptor(const char *uuid, int index) const {
  return (bool)descriptor(uuid, index);
}

BLEDescriptor BLECharacteristic::descriptor(int index) const {
  if (_remote && index >= 0 && index < (int)_remote->descriptorCount()) {
    return BLEDescriptor(_remote->descriptor(index));
  }
  return BLEDescriptor();
}

BLEDescriptor BLECharacteristic::descriptor(const char *uuid) const {
  return descriptor(uuid, 0);
}

BLEDescriptor BLECharacteristic::descriptor(const char *uuid, int index) const {
  if (_remote) {
    for (unsigned int i = 0; i < _remote->descriptorCount(); i++) {
      BLERemoteDescriptor *d = _remote->descriptor(i);
      if (d->hasUuid(uuid) && index-- == 0) {
        return BLEDescriptor(d);
      }
    }
  }
  return BLEDescriptor();
}

bool BLECharacteristic::canRead() {
  return _remote && (properties() & BLERead);
}

bool BLECharacteristic::read() {
  return _remote ? _remote->read() : false;
}

bool BLECharacteristic::canWrite() {
  return _remote && (properties() & (BLEWrite | BLEWriteWithoutResponse));
}

bool BLECharacteristic::canSubscribe() {
  return _remote && (properties() & (BLENotify | BLEIndicate));
}

bool BLECharacteristic::subscribe() {
  if (!_remote) {
    return false;
  }
  // like ArduinoBLE: indications if the characteristic has them, else notifications
  return _remote->writeCccd((properties() & BLEIndicate) ? 0x0002 : 0x0001);
}

bool BLECharacteristic::canUnsubscribe() {
  return canSubscribe();
}

bool BLECharacteristic::unsubscribe() {
  return _remote ? _remote->writeCccd(0x0000) : false;
}

/* BLEService */

BLEService::BLEService() : _local(NULL), _remote(NULL) {}

BLEService::BLEService(const char *uuid) : _local(bleRetain(new BLELocalService(uuid))), _remote(NULL) {}

BLEService::BLEService(const BLEService &other)
  : _local(bleRetain(other._local)), _remote(bleRetain(other._remote)) {}

BLEService::BLEService(BLELocalService *local) : _local(bleRetain(local)), _remote(NULL) {}

BLEService::BLEService(BLERemoteService *remote) : _local(NULL), _remote(bleRetain(remote)) {}

BLEService::~BLEService() {
  bleRelease(_local);
  bleRelease(_remote);
}

BLEService &BLEService::operator=(const BLEService &other) {
  if (this != &other) {
    bleAssign(_local, other._local);
    bleAssign(_remote, other._remote);
  }
  return *this;
}

const char *BLEService::uuid() const {
  if (_local) {
    return _local->uuid();
  }
  return _remote ? _remote->uuid() : "";
}

void BLEService::addCharacteristic(BLECharacteristic &characteristic) {
  if (_local && characteristic.local()) {
    _local->addCharacteristic(characteristic.local());
  }
}

BLEService::operator bool() const {
  return _local != NULL || _remote != NULL;
}

int BLEService::characteristicCount() const {
  if (_local) {
    return _local->characteristicCount();
  }
  return _remote ? _remote->characteristicCount() : 0;
}

bool BLEService::hasCharacteristic(const char *uuid) const {
  return hasCharacteristic(uuid, 0);
}

bool BLEService::hasCharacteristic(const char *uuid, int index) const {
  return (bool)characteristic(uuid, index);
}

BLECharacteristic BLEService::characteristic(int index) const {
  if (index < 0) {
    return BLECharacteristic();
  }
  if (_local) {
    BLELocalCharacteristic *c = _local->characteristic(index);
    return c ? BLECharacteristic(c) : BLECharacteristic();
  }
  if (_remote) {
    BLERemoteCharacteristic *c = _remote->characteristic(index);
    return c ? BLECharacteristic(c) : BLECharacteristic();
  }
  return BLECharacteristic();
}

BLECharacteristic BLEService::characteristic(const char *uuid) const {
  return characteristic(uuid, 0);
}

BLECharacteristic BLEService::characteristic(const char *uuid, int index) const {
  if (_local) {
    BLEUuid wanted(uuid);
    for (unsigned int i = 0; i < _local->characteristicCount(); i++) {
      BLELocalCharacteristic *c = _local->characteristic(i);
      const BLEUuid &have = c->uuidData();
      if (wanted.equals(have.data(), have.length()) && index-- == 0) {
        return BLECharacteristic(c);
      }
    }
  }
  if (_remote) {
    for (unsigned int i = 0; i < _remote->characteristicCount(); i++) {
      BLERemoteCharacteristic *c = _remote->characteristic(i);
      if (c->hasUuid(uuid) && index-- == 0) {
        return BLECharacteristic(c);
      }
    }
  }
  return BLECharacteristic();
}
