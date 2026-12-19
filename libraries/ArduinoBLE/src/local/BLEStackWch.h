/*
  ArduinoBLE for the CH32V208: what the two parts of the WCH stack glue share
  (BLELocalDevice.cpp: the stack and the peripheral role; BLECentral.cpp: the
  central role). Needs WCH's wchble.h.
*/

#ifndef _BLE_STACK_WCH_H_
#define _BLE_STACK_WCH_H_

#include "wch/wchble.h"

/* BLELocalDevice.cpp */

uint8_t bleStackTaskId(void);
// the ATT MTU this side offers (from the link layer buffer size)
uint16_t bleStackMaxMtu(void);
gapBondCBs_t *bleStackBondCallbacks(void);
// the connection interval set with BLE.setConnectionInterval(), else false
bool bleStackConnectionInterval(uint16_t *minimum, uint16_t *maximum, uint16_t *supervisionTimeout);
// pairing mode, IO capabilities, MITM and bonding of both roles, from the sketch's settings
void bleStackApplyBondParameters(void);
bool bleStackPairable(void);

/* BLERandom.cpp */

// collects entropy; before BLE_LibInit(), which may call bleRandomSeed() already
void bleRandomInit(void);
// the stack's srandCB: 32 random bits, also from an interrupt
uint32_t bleRandomSeed(void);
// random bytes with fresh entropy (12 ms): keys, passkeys
void bleRandomBytes(uint8_t *dest, size_t size);

/* BLESecureConnections.cpp */

// the cryptography of LE Secure Connections (P-256, AES-CMAC) for the bond manager
void bleSecureConnectionsInit(void);

/* BLECentral.cpp */

// after GAPRole_CentralInit(): GATT client, scan parameters
void bleCentralInit(void);
void bleCentralStartDevice(void);
// the central role is up (GAP_DEVICE_INIT_DONE_EVENT)
bool bleCentralReady(void);
// a GATT message of the central connection; false if it isn't one
bool bleCentralGattMessage(gattMsgEvent_t *msg);
int bleCentralRssi(uint16_t connHandle);
// the bond manager's pairing state callback, for any connection
void bleCentralPairState(uint16_t connHandle, uint8_t state, uint8_t status);

#endif
