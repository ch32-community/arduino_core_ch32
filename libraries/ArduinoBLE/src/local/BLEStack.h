/*
  ArduinoBLE for the CH32V208: the interface between the API classes and the WCH
  stack glue (BLELocalDevice.cpp for the stack and the peripheral role,
  BLECentral.cpp for the central role)
*/

#ifndef _BLE_STACK_H_
#define _BLE_STACK_H_

#include "BLEDevice.h"

#define BLE_NO_CONNECTION 0xFFFF

class BLELocalCharacteristic;
class BLERemoteService;

/* BLELocalDevice.cpp */

bool bleStackBegin(void);
bool bleStackStarted(void);
// runs the stack once (not from inside a stack callback)
void bleStackPollOnce(void);
// true while the stack runs a callback: don't wait for the stack then
bool bleStackBusy(void);
void bleStackDeviceEvent(BLEDeviceEvent event, const BLEDevice &device);
// sends the current value as notification/indication if the central subscribed
void bleStackSendValue(BLELocalCharacteristic *characteristic);
// the central connected to the peripheral role (an empty BLEDevice without connection)
BLEDevice bleStackCentral();
// the connection to this address, as peripheral or central; BLE_NO_CONNECTION if none
uint16_t bleStackConnection(const uint8_t address[6]);
int bleStackRssi(uint16_t connHandle);
bool bleStackDisconnect(uint16_t connHandle);
String bleStackFormatAddress(const uint8_t address[6]);

/* BLECentral.cpp */

uint16_t bleCentralConnection(void);
// the central connection goes to this address
bool bleCentralPeerIs(const uint8_t address[6]);
bool bleCentralConnect(const BLEDevice &peripheral);
// discovers all services or one (serviceUuid), with their characteristics and descriptors
bool bleCentralDiscover(uint16_t connHandle, const char *serviceUuid);
unsigned int bleCentralServiceCount(uint16_t connHandle);
BLERemoteService *bleCentralService(uint16_t connHandle, unsigned int index);

#endif
