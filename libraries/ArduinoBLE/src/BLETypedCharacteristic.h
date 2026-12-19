/*
  ArduinoBLE for the CH32V208: a characteristic holding one value of type T
  (little-endian on air, like on the CH32V208 itself)
*/

#ifndef _BLE_TYPED_CHARACTERISTIC_H_
#define _BLE_TYPED_CHARACTERISTIC_H_

#include "BLECharacteristic.h"

template <typename T> class BLETypedCharacteristic : public BLECharacteristic {
public:
  BLETypedCharacteristic(const char *uuid, unsigned int permissions);

  int writeValue(T value);
  int setValue(T value) { return writeValue(value); }
  T value(void);

  int writeValueLE(T value) { return writeValue(value); }
  int setValueLE(T value) { return writeValueLE(value); }
  T valueLE(void) { return value(); }

  int writeValueBE(T value) { return writeValue(byteSwap(value)); }
  int setValueBE(T value) { return writeValueBE(value); }
  T valueBE(void) { return byteSwap(value()); }

private:
  T byteSwap(T value);
};

template <typename T>
BLETypedCharacteristic<T>::BLETypedCharacteristic(const char *uuid, unsigned int permissions)
  : BLECharacteristic(uuid, permissions, sizeof(T), true) {
  T value;
  memset(&value, 0x00, sizeof(value));
  writeValue(value);
}

template <typename T> int BLETypedCharacteristic<T>::writeValue(T value) {
  return BLECharacteristic::writeValue((uint8_t *)&value, sizeof(T));
}

template <typename T> T BLETypedCharacteristic<T>::value() {
  T value;
  memset(&value, 0x00, sizeof(value));
  int length = valueLength();
  memcpy(&value, (const void *)BLECharacteristic::value(), (length < (int)sizeof(T)) ? length : sizeof(T));
  return value;
}

template <typename T> T BLETypedCharacteristic<T>::byteSwap(T value) {
  T result;
  uint8_t *src = (uint8_t *)&value;
  uint8_t *dst = (uint8_t *)&result;
  for (unsigned int i = 0; i < sizeof(T); i++) {
    dst[i] = src[sizeof(T) - 1 - i];
  }
  return result;
}

#endif
