/*
  ArduinoBLE on WCH's BLE stack: what the WCH files share.

  WCH's stack (libwchble) is TI's BLE-Stack host (GAPRole, GATTServApp, GAP
  bond manager, TMOS) on WCH's link layer, without an HCI transport, so
  ArduinoBLE's own host can't run on it. ArduinoBLE's files stay as they are;
  these files implement ArduinoBLE's host classes on the stack instead:

  - BLEStackWch.cpp: the stack itself (memory, the TMOS task), the bond
    manager
  - BLEChipWch_<family>.cpp: what depends on the chip (clock, radio
    interrupts, flash for bonds, the TMOS timebase, calibration, transmit
    power, entropy); BLEChipWch.h lists the chips
  - HCI_WCH.cpp: HCIClass on GAPRole (advertising, scanning, connections)
  - ATT_WCH.cpp: ATTClass on GATTServApp (ArduinoBLE's GATT database as the
    stack's services) and the GATT client
  - L2CAPSignaling_WCH.cpp: L2CAPSignalingClass (connection parameters,
    pairing) on GAPRole and the bond manager
*/

#ifndef _BLE_STACK_WCH_H_
#define _BLE_STACK_WCH_H_

#include <Arduino.h>

#include "utility/wch/BLEChipWch.h"

#if defined(ARDUINOBLE_WCH_V20X)
#include "utility/wch/wchble.h"
#endif

// exported by WCH's stack, but not in its header
extern "C" linkDBItem_t *linkDB_Find(uint16_t connectionHandle);

#define BLE_WCH_NO_CONNECTION 0xFFFF

/* BLEStackWch.cpp */

// initialises the stack (once) and starts both GAP roles; true when they're up
bool bleStackBegin(void);
bool bleStackStarted(void);
// runs the stack once; nothing when called from a stack callback (HCIClass::poll())
void bleStackProcess(void);
// a stack callback is running: don't wait for the stack then
bool bleStackBusy(void);
uint8_t bleStackTaskId(void);
// the ATT MTU this side offers (from the link layer buffer size)
uint16_t bleStackMaxMtu(void);
// sends the connection parameter update request of a peripheral connection,
// a few seconds after the connection came up, like WCH's examples
void bleStackRequestParameters(uint16_t connHandle, uint16_t minInterval, uint16_t maxInterval,
                               uint16_t supervisionTimeout);
void bleStackPairingPoll(void);  // the pairing callbacks of the sketch
// pairing: NO, YES or ONCE (L2CAPSignalingClass::setPairingEnabled())
void bleStackSetPairable(uint8_t pairable);
// BLEWch.h
void bleStackSetPasskey(bool isStatic, uint32_t passkey);
uint32_t bleStackPasskey(void);
int8_t bleStackSetTxPower(int dBm);  // returns the level set
bool bleStackDeleteAllBonds(void);
// pairing mode, IO capabilities and bonding of both roles, from the sketch's settings
void bleStackApplyBondParameters(void);
// reapplies them when BLE.setDisplayCode() changed the callback
void bleStackBondCheck(void);
bool bleStackPairable(void);
gapBondCBs_t *bleStackBondCallbacks(void);

/* BLEChipWch_<family>.cpp: the chip */

// before BLE_LibInit(): checks that BLE can run (clock), sets up the chip and
// fills in its part of the stack's configuration (bonding storage and flash
// functions, timing clock, temperature and clock calibration callbacks, MAC
// address); false if BLE can't run
bool bleChipConfigure(bleConfig_t *cfg);
// after BLE_LibInit(): the radio interrupts and the TMOS timebase
bool bleChipStart(void);
// from the stack's task, every few minutes: RF and clock calibration
void bleChipCalibrate(void);
// the stack's transmit power level for at most dBm (the lowest if below);
// *actualDbm: its power
uint8_t bleChipTxPowerLevel(int dBm, int8_t *actualDbm);
// the public address of this chip (also before BLE_LibInit())
void bleChipMacAddress(uint8_t addr[6]);
// interrupts off and back on (the sketch may run in user mode)
uint32_t bleChipIrqOff(void);
void bleChipIrqRestore(uint32_t state);
// entropy for BLERandom.cpp: count samples, each with at least 2 bits of
// physical noise in its low bits
void bleChipEntropy(uint16_t *samples, int count);
// what differs per chip and per call, without being secret (unique ID, a timer)
void bleChipUniqueValues(uint32_t values[4]);

/* HCI_WCH.cpp */

// starts both GAP roles (from the stack's task)
void bleHciStartDevice(void);
bool bleHciRolesStarted(void);
int bleHciConnections(uint16_t handles[], int max);  // the open connections
bool bleHciBegunState(void);  // between BLE.begin() and BLE.end()
// BLE5 (BLEWch): the handler of extended advertising reports and periodic sync
// events (from the stack's callback, GAP_EXT_ADV_DEVICE_INFO_EVENT etc.), and
// what runs in HCI.poll() (BLE.poll())
void bleHciSetBle5Handlers(void (*event)(gapRoleEvent_t *event), void (*poll)(void));
// scanning for a user besides ArduinoBLE's scan, on the PHYs phys
// (GAP_PHY_BIT_*; 0: unchanged); the scan runs while anyone needs it
uint8_t bleHciExtReportFlags(uint8_t eventType);
#define HCI_SCAN_USER_EXTENDED 0x01  // BLEWch.startExtendedScan()
#define HCI_SCAN_USER_SYNC     0x02  // a periodic sync being created
bool bleHciSetScanUser(uint8_t user, bool on, uint8_t phys);
// advertising with the extended advertising parameters set (BLEWch), also
// again after a disconnection
bool bleHciSetExtAdvertising(bool enable);
// outside the stack: registers new services, then starts the advertising that
// waited for them (HCI.poll(), delay())
void bleHciSync(void);

/* ATT_WCH.cpp */

// registers the services that ArduinoBLE's GATT database got since the last
// call with the stack; false if one couldn't be registered
bool bleAttSync(void);
// services that ArduinoBLE's GATT database got and bleAttSync() didn't register yet
bool bleAttPending(void);
// removes all services from the stack
void bleAttClear(void);
// a GATT message for the stack's task (the GATT client, MTU, confirmations)
void bleAttGattMessage(gattMsgEvent_t *msg);
// the bond manager's pairing state, for any connection
void bleAttPairState(uint16_t connHandle, uint8_t state, uint8_t status);
// a connection came up or went down (HCI_WCH.cpp)
void bleAttConnectionUp(uint16_t connHandle);
void bleAttConnectionDown(uint16_t connHandle);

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

#endif
