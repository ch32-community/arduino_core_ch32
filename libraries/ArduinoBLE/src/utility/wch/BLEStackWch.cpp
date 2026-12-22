/*
  ArduinoBLE on WCH's BLE stack: the stack itself

  Modelled on WCH's EVT (EXAM/BLE):

  - BLE_LibInit() with a heap for the stack; the chip's part (clock, radio
    interrupts, bonding storage in flash, the TMOS timebase): BLEChipWch_*.cpp
  - one TMOS task: starting the GAP roles, GATT messages, connection parameter
    updates, RF calibration
  - the bond manager (pairing and bonding of both roles) with ArduinoBLE's
    pairing settings (BLE.setPairable(), BLE.setDisplayCode(),
    BLE.setBinaryConfirmPairing())

  The stack only runs in TMOS_SystemProcess(), i.e. in HCI.poll() (BLE.poll()),
  which the core also calls after every loop(), and in delay().
*/

#include "utility/wch/BLEChipWch.h"

#if defined(ARDUINO_ARCH_CH32)
#if !defined(ARDUINOBLE_WCH)
#error "ArduinoBLE: this chip has no Bluetooth LE radio (ArduinoBLE supports the CH32V208)"
#endif

#include "utility/wch/BLEStackWch.h"

#include "utility/HCI.h"
#include "utility/L2CAPSignaling.h"
#include "local/BLELocalDevice.h"

/* Configuration, can be overridden with -D build flags */

// heap of the stack (WCH's examples: 6 to 8 KB)
#ifndef ARDUINOBLE_MEMHEAP_SIZE
#define ARDUINOBLE_MEMHEAP_SIZE (1024 * 8)
#endif
// maximum data length of one link layer packet: ATT_MTU = BUFF_MAX_LEN - 4
#ifndef ARDUINOBLE_BUFF_MAX_LEN
#define ARDUINOBLE_BUFF_MAX_LEN 251
#endif
// 251: the largest link layer payload; ArduinoBLE's ATT keeps lengths in 8 bits.
// LE Secure Connections need more than 69 (wchble.h: BufMaxLen).
#if ARDUINOBLE_BUFF_MAX_LEN > 251
#error "ARDUINOBLE_BUFF_MAX_LEN: at most 251"
#elif defined(ARDUINOBLE_NO_SECURE_CONNECTIONS) && ARDUINOBLE_BUFF_MAX_LEN < 27
#error "ARDUINOBLE_BUFF_MAX_LEN: 27 to 251"
#elif !defined(ARDUINOBLE_NO_SECURE_CONNECTIONS) && ARDUINOBLE_BUFF_MAX_LEN < 70
#error "ARDUINOBLE_BUFF_MAX_LEN: 70 to 251 (27 with ARDUINOBLE_NO_SECURE_CONNECTIONS)"
#endif
#ifndef ARDUINOBLE_BUFF_NUM
#define ARDUINOBLE_BUFF_NUM 5
#endif
#ifndef ARDUINOBLE_TX_NUM_EVENT
#define ARDUINOBLE_TX_NUM_EVENT 1
#endif
// RF and clock calibration period (WCH: 120 s)
#define BLE_CALIBRATION_PERIOD_MS 120000

/* TMOS events of our task */
#define EVT_START_DEVICE  0x0001
#define EVT_PARAM_UPDATE  0x0002
#define EVT_CALIBRATION   0x0004

// WCH's examples ask for new connection parameters some seconds after the
// connection came up, when the central is done with its service discovery
#define PARAM_UPDATE_DELAY_MS 4000

/* state */

__attribute__((aligned(4))) static uint32_t bleHeap[ARDUINOBLE_MEMHEAP_SIZE / 4];

static bool bleInitialised = false;
static volatile bool blePolling = false;
static uint8_t bleTaskId = INVALID_TASK_ID;
static uint8_t bleTxPower = LL_TX_POWEER_0_DBM;  // the stack's level

static struct {
  uint16_t connHandle;
  uint16_t minInterval;
  uint16_t maxInterval;
  uint16_t supervisionTimeout;
} bleParamRequest = {BLE_WCH_NO_CONNECTION, 0, 0, 0};

static bool bleLibInit(void) {
  // the stack's random numbers: its own generator is predictable (BLERandom.cpp)
  bleRandomInit();

  bleConfig_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.srandCB = bleRandomSeed;
  cfg.MEMAddr = (uint32_t)bleHeap;
  cfg.MEMLen = (uint32_t)sizeof(bleHeap);
  cfg.BufMaxLen = ARDUINOBLE_BUFF_MAX_LEN;
  cfg.BufNumber = ARDUINOBLE_BUFF_NUM;
  cfg.TxNumEvent = ARDUINOBLE_TX_NUM_EVENT;
  cfg.TxPower = bleTxPower;
  // peripheral connections (bits 0-1) and central connections (the bits above).
  // The GATT server keeps per-connection state (indications, prepared writes) for
  // as many connections as the peripheral number, but every connection takes one,
  // also the central role's: 2, for one connection in each role (HCI_WCH.cpp
  // stops advertising while a central is connected, like a controller).
  cfg.ConnectNumber = 2 | (1 << 2);
  if (!bleChipConfigure(&cfg)) {
    return false;
  }
  return BLE_LibInit(&cfg) == SUCCESS && bleChipStart();
}

/* pairing and bonding (both roles share WCH's bond manager) */

extern "C" bStatus_t GAP_TerminateAuth(uint16_t connectionHandle, uint8_t reason);

static uint8_t blePairable = YES;

void bleStackSetPairable(uint8_t pairable) {
  blePairable = pairable;
  if (bleInitialised) {
    bleStackApplyBondParameters();
  }
}

// the passkey of passkey pairing: random per pairing, or fixed
// (BLEWch.setStaticPassKey())
static bool blePasskeyStatic = false;
static uint32_t blePasskey = 0;

void bleStackSetPasskey(bool isStatic, uint32_t passkey) {
  blePasskeyStatic = isStatic;
  blePasskey = isStatic ? passkey % 1000000 : 0;
  if (bleInitialised) {
    bleStackApplyBondParameters();
  }
}

uint32_t bleStackPasskey(void) {
  return blePasskey;
}

bool bleStackPairable(void) {
  return blePairable != NO;
}

// the display callback the bond parameters were set for: BLE.setDisplayCode()
// (ArduinoBLE's) only stores it, also after BLE.begin()
static void (*bleBondDisplayCode)(uint32_t) = NULL;

void bleStackApplyBondParameters(void) {
  bleBondDisplayCode = HCI._displayCode;
  uint8_t mode = blePairable == NO ? GAPBOND_PAIRING_MODE_NO_PAIRING : GAPBOND_PAIRING_MODE_WAIT_FOR_REQ;
  // with a display (BLE.setDisplayCode()) or a fixed passkey: passkey pairing,
  // where this side shows the code; else Just Works. WCH's bond manager has no
  // numeric comparison: the confirmation (BLE.setBinaryConfirmPairing()) is
  // asked when pairing starts.
  bool display = HCI._displayCode != NULL || blePasskeyStatic;
  uint8_t ioCap = display ? GAPBOND_IO_CAP_DISPLAY_ONLY : GAPBOND_IO_CAP_NO_INPUT_NO_OUTPUT;
  uint8_t mitm = display ? TRUE : FALSE;
  uint8_t bonding = TRUE;
  GAPBondMgr_SetParameter(GAPBOND_PERI_PAIRING_MODE, sizeof(mode), &mode);
  GAPBondMgr_SetParameter(GAPBOND_PERI_MITM_PROTECTION, sizeof(mitm), &mitm);
  GAPBondMgr_SetParameter(GAPBOND_PERI_IO_CAPABILITIES, sizeof(ioCap), &ioCap);
  GAPBondMgr_SetParameter(GAPBOND_PERI_BONDING_ENABLED, sizeof(bonding), &bonding);
  GAPBondMgr_SetParameter(GAPBOND_CENT_PAIRING_MODE, sizeof(mode), &mode);
  GAPBondMgr_SetParameter(GAPBOND_CENT_MITM_PROTECTION, sizeof(mitm), &mitm);
  GAPBondMgr_SetParameter(GAPBOND_CENT_IO_CAPABILITIES, sizeof(ioCap), &ioCap);
  GAPBondMgr_SetParameter(GAPBOND_CENT_BONDING_ENABLED, sizeof(bonding), &bonding);
  // the peer lost its bond (e.g. it was reset): pair again if that is allowed
  uint8_t failAction = blePairable == NO ? GAPBOND_FAIL_TERMINATE_LINK : GAPBOND_FAIL_INITIATE_PAIRING;
  GAPBondMgr_SetParameter(GAPBOND_BOND_FAIL_ACTION, sizeof(failAction), &failAction);
  // LE Secure Connections when the peer supports it (the cryptography:
  // BLESecureConnections.cpp), else legacy pairing
#if defined(ARDUINOBLE_NO_SECURE_CONNECTIONS)
  uint8_t sc = FALSE;
#else
  uint8_t sc = TRUE;
#endif
  GAPBondMgr_SetParameter(GAPBOND_PERI_SC_PROTECTION, sizeof(sc), &sc);
  GAPBondMgr_SetParameter(GAPBOND_CENT_SC_PROTECTION, sizeof(sc), &sc);
}

// The bond manager asks for the passcode (Just Works: a code of 0) once per new
// pairing. ArduinoBLE's callbacks (BLE.setBinaryConfirmPairing(),
// BLE.setDisplayCode()) run in poll() as upstream, not in the stack callback:
// they may block (the EncryptedBatteryMonitor example waits 5 s), and the stack
// must keep running meanwhile. GAPBondMgr_PasscodeRsp() may come later (SMP
// timeout: 30 s).
// One request per connection: two peers can pair while a handler blocks.
#define BLE_PENDING_PASSCODES 4
static struct {
  uint16_t connHandle;
  uint8_t uiInputs;
  uint8_t uiOutputs;
} blePendingPasscode[BLE_PENDING_PASSCODES] = {
    {BLE_WCH_NO_CONNECTION, 0, 0},
    {BLE_WCH_NO_CONNECTION, 0, 0},
    {BLE_WCH_NO_CONNECTION, 0, 0},
    {BLE_WCH_NO_CONNECTION, 0, 0},
};

static void blePasscode(uint8_t *deviceAddr, uint16_t connHandle, uint8_t uiInputs, uint8_t uiOutputs) {
  (void)deviceAddr;
  int slot = -1;
  for (int i = 0; i < BLE_PENDING_PASSCODES; i++) {
    if (blePendingPasscode[i].connHandle == connHandle) {
      slot = i;  // asked again: the newer request
      break;
    }
    if (slot < 0 && blePendingPasscode[i].connHandle == BLE_WCH_NO_CONNECTION) {
      slot = i;
    }
  }
  if (slot < 0) {
    return;  // not answered: SMP times out, as with a peer that doesn't respond
  }
  blePendingPasscode[slot].connHandle = connHandle;
  blePendingPasscode[slot].uiInputs = uiInputs;
  blePendingPasscode[slot].uiOutputs = uiOutputs;
}

void bleStackBondCheck(void) {
  if (bleStackStarted() && HCI._displayCode != bleBondDisplayCode) {
    bleStackApplyBondParameters();
  }
}

void bleStackPairingPoll(void) {
  int slot = -1;
  for (int i = 0; i < BLE_PENDING_PASSCODES; i++) {
    if (blePendingPasscode[i].connHandle != BLE_WCH_NO_CONNECTION) {
      slot = i;
      break;
    }
  }
  if (slot < 0) {
    return;
  }
  uint16_t connHandle = blePendingPasscode[slot].connHandle;
  blePendingPasscode[slot].connHandle = BLE_WCH_NO_CONNECTION;
  uint8_t uiInputs = blePendingPasscode[slot].uiInputs;
  uint8_t uiOutputs = blePendingPasscode[slot].uiOutputs;

  uint8_t status = SUCCESS;
  uint32_t passkey = 0;
  if (HCI._binaryConfirmPairing && !HCI._binaryConfirmPairing()) {
    status = SMP_PAIRING_FAILED_UNSPECIFIED;
  } else if (uiOutputs && (HCI._displayCode || blePasskeyStatic)) {
    if (blePasskeyStatic) {
      passkey = blePasskey;
    } else {
      do {
        bleRandomBytes((uint8_t *)&passkey, sizeof(passkey));
      } while (passkey >= 4294000000u);  // 4294 * 10^6: no bias
      passkey %= 1000000;
      blePasskey = passkey;
    }
    if (HCI._displayCode) {
      HCI._displayCode(passkey);
    }
  } else if (uiInputs || uiOutputs) {
    // a code to enter: ArduinoBLE has no API for that
    status = SMP_PAIRING_FAILED_PASSKEY_ENTRY_FAILED;
  }
  if (linkDB_Find(connHandle) != NULL) {
    GAPBondMgr_PasscodeRsp(connHandle, status, passkey);
  }
}

static void blePairState(uint16_t connHandle, uint8_t state, uint8_t status) {
  // encryption with an existing bond doesn't start a pairing: ONCE and NO
  // still let bonded devices in
  if (state == GAPBOND_PAIRING_STATE_STARTED && blePairable == NO) {
    GAP_TerminateAuth(connHandle, SMP_PAIRING_FAILED_UNSPECIFIED);
  }
  if (state == GAPBOND_PAIRING_STATE_COMPLETE) {
    for (int i = 0; i < BLE_PENDING_PASSCODES; i++) {
      if (blePendingPasscode[i].connHandle == connHandle) {
        blePendingPasscode[i].connHandle = BLE_WCH_NO_CONNECTION;  // failed before poll() answered
      }
    }
  }
  if (state == GAPBOND_PAIRING_STATE_COMPLETE && status == SUCCESS && blePairable == ONCE) {
    L2CAPSignaling.setPairingEnabled(NO);
  }
  bleAttPairState(connHandle, state, status);
}

static gapBondCBs_t bleBondCallbacks = {
  blePasscode,
  blePairState,
  NULL,  // OOB
};

gapBondCBs_t *bleStackBondCallbacks(void) {
  return &bleBondCallbacks;
}

/* the TMOS task */

static uint16_t bleProcessEvent(uint8_t taskId, uint16_t events) {
  (void)taskId;
  if (events & SYS_EVENT_MSG) {
    uint8_t *msg = tmos_msg_receive(bleTaskId);
    if (msg != NULL) {
      if (((tmos_event_hdr_t *)msg)->event == GATT_MSG_EVENT) {
        bleAttGattMessage((gattMsgEvent_t *)msg);
        // frees the payload of responses and notifications (nothing for the others)
        GATT_bm_free(&((gattMsgEvent_t *)msg)->msg, ((gattMsgEvent_t *)msg)->method);
      }
      tmos_msg_deallocate(msg);
    }
    return events ^ SYS_EVENT_MSG;
  }
  if (events & EVT_START_DEVICE) {
    bleHciStartDevice();
    return events ^ EVT_START_DEVICE;
  }
  if (events & EVT_PARAM_UPDATE) {
    if (bleParamRequest.connHandle != BLE_WCH_NO_CONNECTION && linkDB_Up(bleParamRequest.connHandle)) {
      GAPRole_PeripheralConnParamUpdateReq(bleParamRequest.connHandle, bleParamRequest.minInterval,
                                           bleParamRequest.maxInterval, 0, bleParamRequest.supervisionTimeout,
                                           bleTaskId);
    }
    bleParamRequest.connHandle = BLE_WCH_NO_CONNECTION;
    return events ^ EVT_PARAM_UPDATE;
  }
  if (events & EVT_CALIBRATION) {
    bleChipCalibrate();
    tmos_start_task(bleTaskId, EVT_CALIBRATION, MS1_TO_SYSTEM_TIME(BLE_CALIBRATION_PERIOD_MS));
    return events ^ EVT_CALIBRATION;
  }
  return 0;
}

void bleStackRequestParameters(uint16_t connHandle, uint16_t minInterval, uint16_t maxInterval,
                               uint16_t supervisionTimeout) {
  bleParamRequest.connHandle = connHandle;
  bleParamRequest.minInterval = minInterval;
  bleParamRequest.maxInterval = maxInterval;
  bleParamRequest.supervisionTimeout = supervisionTimeout;
  tmos_start_task(bleTaskId, EVT_PARAM_UPDATE, MS1_TO_SYSTEM_TIME(PARAM_UPDATE_DELAY_MS));
}

/* the stack */

bool bleStackBegin(void) {
  if (!bleInitialised) {
    if (!bleLibInit()) {
      return false;
    }
    if (GAPRole_PeripheralInit() != SUCCESS || GAPRole_CentralInit() != SUCCESS) {
      return false;
    }
    bleTaskId = TMOS_ProcessEventRegister(bleProcessEvent);

    // the GATT client: responses, notifications and indications come to the task
    GATT_InitClient();
    GATT_RegisterForInd(bleTaskId);

#if !defined(ARDUINOBLE_NO_SECURE_CONNECTIONS)
    bleSecureConnectionsInit();
#endif
    // The GAP and GATT services (0x1800, 0x1801) are ArduinoBLE's own (GATT.cpp),
    // registered like the sketch's services (ATT_WCH.cpp): no GGS_AddService()
    // and GATTServApp_AddService() here.

    bleInitialised = true;
    bleStackApplyBondParameters();

    tmos_set_event(bleTaskId, EVT_START_DEVICE);
    tmos_start_task(bleTaskId, EVT_CALIBRATION, MS1_TO_SYSTEM_TIME(BLE_CALIBRATION_PERIOD_MS));
  }

  // wait for both roles to come up, so that the address is known and advertising
  // and scanning work
  uint32_t start = millis();
  while (!bleHciRolesStarted() && millis() - start < 1000) {
    bleStackProcess();
  }
  return bleHciRolesStarted();
}

bool bleStackStarted(void) {
  return bleInitialised;
}

void bleStackProcess(void) {
  if (!bleInitialised || blePolling) {
    return;
  }
  blePolling = true;
  // on every path into the stack (HCI.poll(), delay(), the stack's own waits):
  // a pairing request it answers now uses the current callbacks
  bleStackBondCheck();
  TMOS_SystemProcess();
  blePolling = false;
}

bool bleStackBusy(void) {
  return blePolling;
}

uint8_t bleStackTaskId(void) {
  return bleTaskId;
}

uint16_t bleStackMaxMtu(void) {
  return ARDUINOBLE_BUFF_MAX_LEN - 4;  // L2CAP header
}

/* BLEWch.h */

int8_t bleStackSetTxPower(int dBm) {
  int8_t actual;
  bleTxPower = bleChipTxPowerLevel(dBm, &actual);
  if (bleInitialised) {
    LL_SetTxPowerLevel(bleTxPower);
  }
  return actual;
}

bool bleStackDeleteAllBonds(void) {
  if (!bleInitialised) {
    return false;
  }
  return GAPBondMgr_SetParameter(GAPBOND_ERASE_ALLBONDS, 0, NULL) == SUCCESS;
}

// called by the core after every loop()
// called by the core's delay(): the link layer is a task of the stack, a
// connection drops when the sketch waits longer than the supervision timeout.
// Only the stack turns here (nothing while it is already running); ArduinoBLE's
// events are handled in BLE.poll(), as upstream.
extern "C" void CH32_BLE_Delay(void) {
  bleHciSync();  // services added since: in the stack before it answers a request
  bleStackProcess();
}

extern "C" void CH32_BLE_Task(void) {
  if (bleInitialised) {
    BLE.poll();
  }
}

#endif  // ARDUINO_ARCH_CH32
