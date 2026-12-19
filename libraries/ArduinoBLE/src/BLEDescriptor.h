/*
  ArduinoBLE for the CH32V208: a descriptor, of a local characteristic (read-only)
  or of a peripheral's characteristic (central role)
*/

#ifndef _BLE_DESCRIPTOR_H_
#define _BLE_DESCRIPTOR_H_

#include <Arduino.h>

class BLELocalDescriptor;
class BLERemoteDescriptor;

class BLEDescriptor {
public:
  BLEDescriptor();
  BLEDescriptor(const char *uuid, const uint8_t value[], int valueSize);
  BLEDescriptor(const char *uuid, const char *value);
  BLEDescriptor(const BLEDescriptor &other);
  BLEDescriptor(BLERemoteDescriptor *remote);
  virtual ~BLEDescriptor();

  BLEDescriptor &operator=(const BLEDescriptor &other);

  const char *uuid() const;

  int valueSize() const;
  const uint8_t *value() const;
  int valueLength() const;
  uint8_t operator[](int offset) const;

  // of a peripheral's descriptor: reads it first
  int readValue(uint8_t value[], int length);
  int readValue(void *value, int length);
  int readValue(uint8_t &value);
  int readValue(int8_t &value);
  int readValue(uint16_t &value);
  int readValue(int16_t &value);
  int readValue(uint32_t &value);
  int readValue(int32_t &value);

  operator bool() const;

  // a peripheral's descriptor: read the value from it
  bool read();

protected:
  friend class BLECharacteristic;
  BLELocalDescriptor *local() { return _local; }

private:
  BLELocalDescriptor *_local;
  BLERemoteDescriptor *_remote;
};

#endif
