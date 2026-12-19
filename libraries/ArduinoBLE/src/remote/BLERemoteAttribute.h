/*
  ArduinoBLE for the CH32V208: the attributes of a peripheral that the central role
  discovered (BLEDevice::discoverAttributes()). BLEService, BLECharacteristic and
  BLEDescriptor are handles to these, like to the local ones.
*/

#ifndef _BLE_REMOTE_ATTRIBUTE_H_
#define _BLE_REMOTE_ATTRIBUTE_H_

#include <Arduino.h>

#include "BLECharacteristic.h"
#include "local/BLELocalAttribute.h"  // BLEPtrList

class BLERemoteAttribute {
public:
  BLERemoteAttribute(const uint8_t *uuid, uint8_t uuidLength, uint16_t connHandle);
  virtual ~BLERemoteAttribute() {}

  const char *uuid() const { return _uuidStr; }
  const uint8_t *uuidData() const { return _uuid; }
  uint8_t uuidLength() const { return _uuidLength; }
  bool hasUuid(const char *uuid) const;

  int retain() { return ++_refCount; }
  int release() { return --_refCount; }

  uint16_t connHandle() const { return _connHandle; }
  // the link is gone: the attribute keeps its last value but can't be read or written
  virtual void disconnect() { _connHandle = 0xFFFF; }

private:
  char _uuidStr[37];
  uint8_t _uuid[16];
  uint8_t _uuidLength;
  int _refCount;

protected:
  uint16_t _connHandle;
};

// a value buffer that grows as needed
class BLERemoteValue {
public:
  BLERemoteValue() : _value(NULL), _length(0) {}
  ~BLERemoteValue() { free(_value); }
  bool set(const uint8_t *value, int length);
  const uint8_t *data() const { return _value; }
  int length() const { return _length; }
  uint8_t at(int offset) const { return (offset >= 0 && offset < _length) ? _value[offset] : 0; }

private:
  BLERemoteValue(const BLERemoteValue &);
  BLERemoteValue &operator=(const BLERemoteValue &);
  uint8_t *_value;
  int _length;
};

class BLERemoteDescriptor : public BLERemoteAttribute {
public:
  BLERemoteDescriptor(const uint8_t *uuid, uint8_t uuidLength, uint16_t connHandle, uint16_t handle);

  uint16_t handle() const { return _handle; }
  const uint8_t *value() const { return _value.data(); }
  int valueLength() const { return _value.length(); }
  uint8_t operator[](int offset) const { return _value.at(offset); }

  bool read();
  bool writeValue(const uint8_t value[], int length);

private:
  uint16_t _handle;
  BLERemoteValue _value;
};

class BLERemoteCharacteristic : public BLERemoteAttribute {
public:
  BLERemoteCharacteristic(const uint8_t *uuid, uint8_t uuidLength, uint16_t connHandle, uint8_t properties,
                          uint16_t valueHandle);
  virtual ~BLERemoteCharacteristic();

  uint8_t properties() const { return _properties; }
  uint16_t valueHandle() const { return _valueHandle; }
  const uint8_t *value() const { return _value.data(); }
  int valueLength() const { return _value.length(); }
  uint8_t operator[](int offset) const { return _value.at(offset); }

  bool read();
  int writeValue(const uint8_t value[], int length, bool withResponse);
  bool writeCccd(uint16_t value);
  bool valueUpdated();
  bool updatedValueRead();

  void setEventHandler(int event, BLECharacteristicEventHandler handler);
  void addDescriptor(BLERemoteDescriptor *descriptor);
  unsigned int descriptorCount() const { return _descriptors.size(); }
  BLERemoteDescriptor *descriptor(unsigned int i) const { return _descriptors.get(i); }

  // a notification or indication from the peripheral
  void valueFromPeripheral(const BLEDevice &peripheral, const uint8_t value[], int length);
  virtual void disconnect();

  uint16_t endHandle;  // last handle of the characteristic, for the descriptor discovery

private:
  uint8_t _properties;
  uint16_t _valueHandle;
  BLERemoteValue _value;
  bool _valueUpdated;
  bool _updatedValueRead;
  BLECharacteristicEventHandler _updatedHandler;
  BLEPtrList<BLERemoteDescriptor *> _descriptors;
};

class BLERemoteService : public BLERemoteAttribute {
public:
  BLERemoteService(const uint8_t *uuid, uint8_t uuidLength, uint16_t connHandle, uint16_t startHandle,
                   uint16_t endHandle);
  virtual ~BLERemoteService();

  uint16_t startHandle() const { return _startHandle; }
  uint16_t endHandle() const { return _endHandle; }
  void addCharacteristic(BLERemoteCharacteristic *characteristic);
  unsigned int characteristicCount() const { return _characteristics.size(); }
  BLERemoteCharacteristic *characteristic(unsigned int i) const { return _characteristics.get(i); }
  virtual void disconnect();

private:
  uint16_t _startHandle;
  uint16_t _endHandle;
  BLEPtrList<BLERemoteCharacteristic *> _characteristics;
};

// releases an attribute object, deleting it when nothing refers to it any more
template <typename T> static inline void bleRemoteRelease(T *attribute) {
  if (attribute != NULL && attribute->release() == 0) {
    delete attribute;
  }
}

#endif
