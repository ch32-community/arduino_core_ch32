/*
  ArduinoBLE for the CH32V208: UUID parsing ("180F" or
  "19B10000-E8F2-537E-4F6C-D104768A1214") into the little-endian form used on air
*/

#ifndef _BLE_UUID_H_
#define _BLE_UUID_H_

#include <Arduino.h>

class BLEUuid {
public:
  BLEUuid(const char *str);

  const char *str() const { return _str; }
  const uint8_t *data() const { return _data; }
  uint8_t length() const { return _length; }  // 2 or 16, 0 if invalid

  // the text ArduinoBLE gives UUIDs of remote attributes: "2a19" or
  // "19b10001-e8f2-537e-4f6c-d104768a1214" (lowercase)
  static void toString(const uint8_t *data, uint8_t length, char str[37]);
  // the same UUID; a 16-bit UUID equals its 128-bit form with the Base UUID
  static bool equal(const uint8_t *a, uint8_t aLength, const uint8_t *b, uint8_t bLength);
  bool equals(const uint8_t *data, uint8_t length) const { return equal(_data, _length, data, length); }

private:
  const char *_str;
  uint8_t _data[16];
  uint8_t _length;
};

#endif
