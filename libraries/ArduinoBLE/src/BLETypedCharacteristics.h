/*
  ArduinoBLE for the CH32V208: the typed characteristics of ArduinoBLE
*/

#ifndef _BLE_TYPED_CHARACTERISTICS_H_
#define _BLE_TYPED_CHARACTERISTICS_H_

#include "BLETypedCharacteristic.h"

class BLEBoolCharacteristic : public BLETypedCharacteristic<bool> {
public:
  BLEBoolCharacteristic(const char *uuid, unsigned int properties);
};

class BLEBooleanCharacteristic : public BLETypedCharacteristic<bool> {
public:
  BLEBooleanCharacteristic(const char *uuid, unsigned int properties);
};

class BLECharCharacteristic : public BLETypedCharacteristic<char> {
public:
  BLECharCharacteristic(const char *uuid, unsigned int properties);
};

class BLEUnsignedCharCharacteristic : public BLETypedCharacteristic<unsigned char> {
public:
  BLEUnsignedCharCharacteristic(const char *uuid, unsigned int properties);
};

class BLEByteCharacteristic : public BLETypedCharacteristic<byte> {
public:
  BLEByteCharacteristic(const char *uuid, unsigned int properties);
};

class BLEShortCharacteristic : public BLETypedCharacteristic<short> {
public:
  BLEShortCharacteristic(const char *uuid, unsigned int properties);
};

class BLEUnsignedShortCharacteristic : public BLETypedCharacteristic<unsigned short> {
public:
  BLEUnsignedShortCharacteristic(const char *uuid, unsigned int properties);
};

class BLEWordCharacteristic : public BLETypedCharacteristic<word> {
public:
  BLEWordCharacteristic(const char *uuid, unsigned int properties);
};

class BLEIntCharacteristic : public BLETypedCharacteristic<int> {
public:
  BLEIntCharacteristic(const char *uuid, unsigned int properties);
};

class BLEUnsignedIntCharacteristic : public BLETypedCharacteristic<unsigned int> {
public:
  BLEUnsignedIntCharacteristic(const char *uuid, unsigned int properties);
};

class BLELongCharacteristic : public BLETypedCharacteristic<long> {
public:
  BLELongCharacteristic(const char *uuid, unsigned int properties);
};

class BLEUnsignedLongCharacteristic : public BLETypedCharacteristic<unsigned long> {
public:
  BLEUnsignedLongCharacteristic(const char *uuid, unsigned int properties);
};

class BLEFloatCharacteristic : public BLETypedCharacteristic<float> {
public:
  BLEFloatCharacteristic(const char *uuid, unsigned int properties);
};

class BLEDoubleCharacteristic : public BLETypedCharacteristic<double> {
public:
  BLEDoubleCharacteristic(const char *uuid, unsigned int properties);
};

#endif
