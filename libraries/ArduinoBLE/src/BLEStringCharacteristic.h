/*
  ArduinoBLE for the CH32V208: a characteristic holding a String
*/

#ifndef _BLE_STRING_CHARACTERISTIC_H_
#define _BLE_STRING_CHARACTERISTIC_H_

#include <Arduino.h>

#include "BLECharacteristic.h"

class BLEStringCharacteristic : public BLECharacteristic {
public:
  BLEStringCharacteristic(const char *uuid, unsigned int properties, int valueSize);

  int writeValue(const String &value);
  int setValue(const String &value) { return writeValue(value); }
  String value(void);
};

#endif
