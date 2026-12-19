/*
  ArduinoBLE for the CH32V208: the attribute objects behind BLEService,
  BLECharacteristic and BLEDescriptor. The public classes are handles to these,
  so copies of a BLECharacteristic share one value, like in ArduinoBLE.
*/

#ifndef _BLE_LOCAL_ATTRIBUTE_H_
#define _BLE_LOCAL_ATTRIBUTE_H_

#include <Arduino.h>

#include "BLEUuid.h"
#include "BLECharacteristic.h"

// small growable array of pointers, enough for attribute lists
template <typename T> class BLEPtrList {
public:
  BLEPtrList() : _items(NULL), _size(0), _capacity(0) {}
  ~BLEPtrList() { free(_items); }
  bool add(T item) {
    if (_size == _capacity) {
      unsigned int capacity = _capacity ? _capacity * 2 : 4;
      T *items = (T *)realloc(_items, capacity * sizeof(T));
      if (items == NULL) {
        return false;
      }
      _items = items;
      _capacity = capacity;
    }
    _items[_size++] = item;
    return true;
  }
  unsigned int size() const { return _size; }
  T get(unsigned int i) const { return (i < _size) ? _items[i] : NULL; }

private:
  BLEPtrList(const BLEPtrList &);
  BLEPtrList &operator=(const BLEPtrList &);
  T *_items;
  unsigned int _size;
  unsigned int _capacity;
};

class BLELocalAttribute {
public:
  BLELocalAttribute(const char *uuid) : _uuid(uuid), _refCount(0) {}
  virtual ~BLELocalAttribute() {}

  const char *uuid() const { return _uuid.str(); }
  const BLEUuid &uuidData() const { return _uuid; }

  int retain() { return ++_refCount; }
  int release() { return --_refCount; }

private:
  BLEUuid _uuid;
  int _refCount;
};

class BLELocalDescriptor : public BLELocalAttribute {
public:
  BLELocalDescriptor(const char *uuid, const uint8_t value[], int valueSize);
  virtual ~BLELocalDescriptor();

  int valueSize() const { return _valueSize; }
  const uint8_t *value() const { return _value; }

private:
  uint8_t *_value;
  int _valueSize;
};

class BLELocalCharacteristic : public BLELocalAttribute {
public:
  BLELocalCharacteristic(const char *uuid, uint16_t properties, int valueSize, bool fixedLength);
  BLELocalCharacteristic(const char *uuid, uint16_t properties, const char *value);
  virtual ~BLELocalCharacteristic();

  uint8_t properties() const { return _properties; }
  uint16_t permissions() const { return _permissions; }  // BLEPermission bits
  int valueSize() const { return _valueSize; }
  bool fixedLength() const { return _fixedLength; }
  const uint8_t *value() const { return _value; }
  int valueLength() const { return _valueLength; }

  // from the sketch: store the value and notify/indicate a subscribed central
  int writeValue(const uint8_t value[], int length);
  bool written();
  bool subscribed() const { return _cccValue != 0; }

  void addDescriptor(BLELocalDescriptor *descriptor);
  unsigned int descriptorCount() const { return _descriptors.size(); }
  BLELocalDescriptor *descriptor(unsigned int i) const { return _descriptors.get(i); }

  void setEventHandler(int event, BLECharacteristicEventHandler handler);

  // used by the stack glue (BLELocalDevice.cpp)
  uint8_t *propertiesPtr() { return &_properties; }
  // a write from the central: returns an ATT error code or 0
  uint8_t writeFromCentral(const uint8_t value[], int length, int offset);
  void cccChanged(uint16_t value);
  void resetCcc() { _cccValue = 0; }
  uint16_t cccValue() const { return _cccValue; }
  void readFromCentral();
  void *gattValueAttr;  // gattAttribute_t of the value, set when the service is registered
  void *gattCccTable;   // gattCharCfg_t[] of the CCCD, NULL without notify/indicate

private:
  void callEventHandler(int event);

  uint8_t _properties;
  uint16_t _permissions;
  int _valueSize;
  bool _fixedLength;
  uint8_t *_value;
  int _valueLength;
  bool _written;
  uint16_t _cccValue;
  BLECharacteristicEventHandler _eventHandlers[BLECharacteristicEventLast];
  BLEPtrList<BLELocalDescriptor *> _descriptors;
};

class BLELocalService : public BLELocalAttribute {
public:
  BLELocalService(const char *uuid);
  virtual ~BLELocalService();

  void addCharacteristic(BLELocalCharacteristic *characteristic);
  unsigned int characteristicCount() const { return _characteristics.size(); }
  BLELocalCharacteristic *characteristic(unsigned int i) const { return _characteristics.get(i); }

  // used by the stack glue: the GATT table, built when the service is added to BLE
  void *gattTable;        // gattAttribute_t[]
  uint16_t gattCount;
  BLELocalAttribute **gattOwners;  // owner of each table entry, NULL for declarations
  uint8_t *gattKinds;              // what each entry is (see BLELocalDevice.cpp)
  void *gattServiceType;           // gattAttrType_t for the service declaration

private:
  BLEPtrList<BLELocalCharacteristic *> _characteristics;
};

#endif
