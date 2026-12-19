/*
  ArduinoBLE for the CH32V208: the attribute objects behind BLEService,
  BLECharacteristic and BLEDescriptor
*/

#include "BLELocalAttribute.h"
#include "BLEStack.h"

// ATT error codes (Core Specification, Vol 3, Part F, 3.4.1.1)
#define ATT_ERR_INVALID_OFFSET     0x07
#define ATT_ERR_INVALID_VALUE_SIZE 0x0d

BLELocalDescriptor::BLELocalDescriptor(const char *uuid, const uint8_t value[], int valueSize)
  : BLELocalAttribute(uuid), _value(NULL), _valueSize(0) {
  // NUL-terminated: WCH's stack answers reads of a User Description (0x2901)
  // itself, with strlen() as the length
  if (valueSize > 0) {
    _value = (uint8_t *)malloc(valueSize + 1);
    if (_value != NULL) {
      memcpy(_value, value, valueSize);
      _value[valueSize] = 0;
      _valueSize = valueSize;
    }
  }
}

BLELocalDescriptor::~BLELocalDescriptor() {
  free(_value);
}

BLELocalCharacteristic::BLELocalCharacteristic(const char *uuid, uint16_t properties, int valueSize, bool fixedLength)
  : BLELocalAttribute(uuid), gattValueAttr(NULL), gattCccTable(NULL), _properties(properties & 0xFF), _permissions(properties & 0xFF00),
    _valueSize(valueSize), _fixedLength(fixedLength), _value(NULL), _valueLength(0),
    _written(false), _cccValue(0) {
  memset(_eventHandlers, 0, sizeof(_eventHandlers));
  if (_valueSize < 0) {
    _valueSize = 0;
  }
  if (_valueSize > 512) {
    _valueSize = 512;  // ATT maximum
  }
  if (_valueSize > 0) {
    _value = (uint8_t *)calloc(_valueSize, 1);
    if (_value == NULL) {
      _valueSize = 0;
    }
  }
  if (_fixedLength) {
    _valueLength = _valueSize;
  }
}

BLELocalCharacteristic::BLELocalCharacteristic(const char *uuid, uint16_t properties, const char *value)
  : BLELocalCharacteristic(uuid, properties, strlen(value), false) {
  writeValue((const uint8_t *)value, strlen(value));
}

BLELocalCharacteristic::~BLELocalCharacteristic() {
  for (unsigned int i = 0; i < _descriptors.size(); i++) {
    BLELocalDescriptor *d = _descriptors.get(i);
    if (d->release() == 0) {
      delete d;
    }
  }
  free(_value);
}

int BLELocalCharacteristic::writeValue(const uint8_t value[], int length) {
  if (length > _valueSize) {
    length = _valueSize;
  }
  if (length < 0) {
    length = 0;
  }
  if (length > 0) {
    memcpy(_value, value, length);
  }
  if (!_fixedLength) {
    _valueLength = length;
  }
  if (_properties & (BLENotify | BLEIndicate)) {
    bleStackSendValue(this);
  }
  return 1;
}

bool BLELocalCharacteristic::written() {
  bool written = _written;
  _written = false;
  return written;
}

void BLELocalCharacteristic::addDescriptor(BLELocalDescriptor *descriptor) {
  descriptor->retain();
  _descriptors.add(descriptor);
}

void BLELocalCharacteristic::setEventHandler(int event, BLECharacteristicEventHandler handler) {
  if (event >= 0 && event < BLECharacteristicEventLast) {
    _eventHandlers[event] = handler;
  }
}

void BLELocalCharacteristic::callEventHandler(int event) {
  if (_eventHandlers[event] != NULL) {
    _eventHandlers[event](bleStackCentral(), BLECharacteristic(this));
  }
}

uint8_t BLELocalCharacteristic::writeFromCentral(const uint8_t value[], int length, int offset) {
  if (offset > _valueSize) {
    return ATT_ERR_INVALID_OFFSET;
  }
  if (offset + length > _valueSize) {
    return ATT_ERR_INVALID_VALUE_SIZE;
  }
  if (_fixedLength && offset == 0 && length != _valueSize) {
    return ATT_ERR_INVALID_VALUE_SIZE;
  }
  memcpy(&_value[offset], value, length);
  if (!_fixedLength) {
    _valueLength = offset + length;
  }
  _written = true;
  callEventHandler(BLEWritten);
  return 0;
}

void BLELocalCharacteristic::readFromCentral() {
  callEventHandler(BLERead);
}

void BLELocalCharacteristic::cccChanged(uint16_t value) {
  bool before = _cccValue != 0;
  _cccValue = value;
  bool after = _cccValue != 0;
  if (!before && after) {
    callEventHandler(BLESubscribed);
  } else if (before && !after) {
    callEventHandler(BLEUnsubscribed);
  }
}

BLELocalService::BLELocalService(const char *uuid)
  : BLELocalAttribute(uuid), gattTable(NULL), gattCount(0), gattOwners(NULL), gattKinds(NULL),
    gattServiceType(NULL) {}

BLELocalService::~BLELocalService() {
  // a service registered with the stack is never freed (the stack keeps the table)
  for (unsigned int i = 0; i < _characteristics.size(); i++) {
    BLELocalCharacteristic *c = _characteristics.get(i);
    if (c->release() == 0) {
      delete c;
    }
  }
}

void BLELocalService::addCharacteristic(BLELocalCharacteristic *characteristic) {
  characteristic->retain();
  _characteristics.add(characteristic);
}
