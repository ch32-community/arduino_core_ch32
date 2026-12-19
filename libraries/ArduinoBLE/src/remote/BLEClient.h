/*
  ArduinoBLE for the CH32V208: the GATT client procedures of the central role
  (BLECentral.cpp) that the remote attribute objects use. They block until the
  peripheral answered, running the stack meanwhile.
*/

#ifndef _BLE_CLIENT_H_
#define _BLE_CLIENT_H_

#include "BLEDevice.h"

class BLERemoteValue;

bool bleClientConnected(uint16_t connHandle);
// reads a value of any length (Read, then Read Blob for the rest)
bool bleClientRead(uint16_t connHandle, uint16_t handle, BLERemoteValue &value);
// writes a value of any length (Write or Prepare/Execute Write), or a Write Command
bool bleClientWrite(uint16_t connHandle, uint16_t handle, const uint8_t *value, int length, bool withResponse);
// the largest value a notification or a Write Command can carry
int bleClientMaxValueLength(uint16_t connHandle);

#endif
