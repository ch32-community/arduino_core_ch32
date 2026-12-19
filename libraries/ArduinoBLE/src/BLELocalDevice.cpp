/*
  ArduinoBLE for the CH32V208: the local device ("BLE") and the glue to WCH's BLE
  stack (libwchble.a V1.4)

  Modelled on WCH's EVT (EVT/EXAM/BLE: HAL/MCU.c, HAL/RTC.c, Peripheral) and on
  DeqingSun's CH573 port of the BLEPeripheral API. The stack is TI's BLE-Stack
  host (GAPRole, GATTServApp, TMOS = OSAL) on WCH's link layer:

  - BLE_LibInit() with a heap for the stack, bonding storage in flash (SNV) and
    the radio interrupts BB/LLE (LLE via ble_task_scheduler.S)
  - TMOS timebase: the RTC, clocked by the LSI (calibrated) or the LSE
  - one TMOS task for the peripheral role: GAP state changes, GATT messages
  - every BLEService becomes one GATT table (gattAttribute_t[]), registered with
    GATTServApp_RegisterService(); its read/write callbacks map the requests to
    the BLELocalCharacteristic/BLELocalDescriptor objects

  The stack only runs in TMOS_SystemProcess(), i.e. in BLE.poll(), which the
  core also calls after every loop(). Event handlers run from there.
*/

#if defined(CH32V20x_D8W)

#include "BLELocalDevice.h"
#include "local/BLELocalAttribute.h"
#include "local/BLEStack.h"
#include "local/BLEStackWch.h"

/* Configuration, can be overridden with -D build flags */

// heap of the stack (WCH's examples: 6 to 8 KB)
#ifndef ARDUINOBLE_MEMHEAP_SIZE
#define ARDUINOBLE_MEMHEAP_SIZE (1024 * 8)
#endif
// maximum data length of one link layer packet: ATT_MTU = BUFF_MAX_LEN - 4
#ifndef ARDUINOBLE_BUFF_MAX_LEN
#define ARDUINOBLE_BUFF_MAX_LEN 251
#endif
#ifndef ARDUINOBLE_BUFF_NUM
#define ARDUINOBLE_BUFF_NUM 5
#endif
#ifndef ARDUINOBLE_TX_NUM_EVENT
#define ARDUINOBLE_TX_NUM_EVENT 1
#endif
// bonding storage: 3 blocks of 256 bytes at the end of the 480 KB flash,
// behind the 448 KB the linker uses for code
#ifndef ARDUINOBLE_SNV_ADDR
#define ARDUINOBLE_SNV_ADDR 0x08077C00
#endif
#ifndef ARDUINOBLE_SNV_NUM
#define ARDUINOBLE_SNV_NUM 3
#endif
// -DARDUINOBLE_LSE: use a 32.768 kHz crystal on PC14/PC15 instead of the LSI
#if defined(ARDUINOBLE_LSE)
#define BLE_CLOCK_FREQUENCY (32768 / 2)
#define BLE_CLOCK_ACCURACY  50
#else
#define BLE_CLOCK_FREQUENCY (CAB_LSIFQ / 2)
#define BLE_CLOCK_ACCURACY  1000
#endif
// RF and LSI calibration period (WCH: 120 s)
#define BLE_CALIBRATION_PERIOD_MS 120000

/* TMOS events of our task */
#define EVT_START_DEVICE  0x0001
#define EVT_READ_RSSI     0x0002
#define EVT_PARAM_UPDATE  0x0004
#define EVT_CALIBRATION   0x0008

#define RSSI_PERIOD_MS        1000
#define PARAM_UPDATE_DELAY_MS 4000

/* what an entry of a service's GATT table is */
enum {
  KIND_SERVICE = 0,
  KIND_CHAR_DECL,
  KIND_CHAR_VALUE,
  KIND_CCCD,
  KIND_DESCRIPTOR,
};

/* state */

__attribute__((aligned(4))) static uint32_t bleHeap[ARDUINOBLE_MEMHEAP_SIZE / 4];

extern "C" {
uint32_t g_LLE_IRQLibHandlerLocation;  // used by ble_task_scheduler.o

// LLE_IRQHandler and the ecall handlers come from ble_task_scheduler.o in
// libwchble.a. The core has weak defaults for them, and weak definitions don't
// pull an object out of an archive: this strong reference does.
void LLE_IRQHandler(void);
}
__attribute__((used)) static void (*const bleKeepScheduler)(void) = LLE_IRQHandler;

static bool bleStarted = false;
static bool bleRoleStarted = false;
static volatile bool blePolling = false;
static uint8_t bleTaskId = INVALID_TASK_ID;

static uint16_t bleConnHandle = GAP_CONNHANDLE_INIT;
static uint8_t bleConnAddrType = 0;
static uint8_t bleConnAddr[B_ADDR_LEN];
static uint16_t bleMtu = ATT_MTU_SIZE;
static int bleRssi = 127;
static volatile bool bleIndicationPending = false;

static bool bleAdvertisingWanted = false;
static bool bleConnectable = true;
static uint16_t bleAdvInterval = 160;  // 100 ms, like ArduinoBLE
static bool bleConnIntervalSet = false;
static uint16_t bleConnIntervalMin = 6;
static uint16_t bleConnIntervalMax = 100;
static uint16_t bleSupervisionTimeout = 100;  // 1 s
static uint8_t bleTxPower = LL_TX_POWEER_0_DBM;
static const char *bleDeviceName = "Arduino";
static uint16_t bleAppearance = 0;
static bool bleAppearanceSet = false;

static BLEDeviceEventHandler bleDeviceEventHandlers[BLEDeviceLastEvent];

// all services added with BLE.addService(), registered ones have a GATT table
static BLEPtrList<BLELocalService *> bleServices;

/* hardware glue, from WCH's HAL (MCU.c, RTC.c) */

extern "C" void BB_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
extern "C" void BB_IRQHandler(void) {
  BB_IRQLibHandler();
}

static uint32_t bleReadFlash(uint32_t addr, uint32_t num, uint32_t *pBuf) {
  memcpy(pBuf, (const void *)addr, num * 4);
  return 0;
}

// Writes one 256 byte page of bonding data (the stack writes a block at a time),
// like WCH's FLASH_*_Fast() functions. While the flash is unlocked for fast
// programming, instructions can't be fetched from the flash beyond the zero-wait
// part (an illegal instruction exception): so this runs from .highcode, which the
// linker script puts first, calls nothing and keeps interrupts off.
#define BLE_FLASH_KEY1 0x45670123
#define BLE_FLASH_KEY2 0xCDEF89AB
#define BLE_FLASH_CR_STRT 0x00000040
#define BLE_FLASH_CR_LOCK 0x00000080
#define BLE_FLASH_CR_PAGE_PG 0x00010000
#define BLE_FLASH_CR_PAGE_ER 0x00020000
#define BLE_FLASH_CR_PG_STRT 0x00200000
#define BLE_FLASH_SR_BSY 0x00000001
#define BLE_FLASH_SR_WR_BSY 0x00000002

__attribute__((section(".highcode"), noinline)) static uint32_t bleWriteFlash(uint32_t addr, uint32_t num,
                                                                             uint32_t *pBuf) {
  (void)num;
  // interrupts off with QingKe's gintenr (0x800): the sketch runs in user mode,
  // where mstatus isn't accessible
  uint32_t gintenr;
  __asm__ volatile("csrrc %0, 0x800, %1" : "=r"(gintenr) : "r"(0x88));
  addr &= 0xFFFFFF00;

  FLASH->KEYR = BLE_FLASH_KEY1;
  FLASH->KEYR = BLE_FLASH_KEY2;
  FLASH->MODEKEYR = BLE_FLASH_KEY1;
  FLASH->MODEKEYR = BLE_FLASH_KEY2;

  FLASH->CTLR |= BLE_FLASH_CR_PAGE_ER;
  FLASH->ADDR = addr;
  FLASH->CTLR |= BLE_FLASH_CR_STRT;
  while (FLASH->STATR & BLE_FLASH_SR_BSY) {
  }
  FLASH->CTLR &= ~BLE_FLASH_CR_PAGE_ER;

  FLASH->CTLR |= BLE_FLASH_CR_PAGE_PG;
  while (FLASH->STATR & (BLE_FLASH_SR_BSY | BLE_FLASH_SR_WR_BSY)) {
  }
  volatile uint32_t *dst = (volatile uint32_t *)addr;
  for (int i = 0; i < 64; i++) {
    dst[i] = pBuf[i];
    while (FLASH->STATR & BLE_FLASH_SR_WR_BSY) {
    }
  }
  FLASH->CTLR |= BLE_FLASH_CR_PG_STRT;
  while (FLASH->STATR & BLE_FLASH_SR_BSY) {
  }
  FLASH->CTLR &= ~BLE_FLASH_CR_PAGE_PG;

  FLASH->CTLR |= BLE_FLASH_CR_LOCK;
  __asm__ volatile("csrs 0x800, %0" : : "r"(gintenr & 0x88));
  return 0;
}

#if !defined(ARDUINOBLE_LSE)
static void bleCalibrateLsi(void) {
  Calibration_LSI(Level_64);
}
#endif

// internal temperature: the stack recalibrates the RF on a change of > 7 degrees.
// Saves and restores ADC1, which analogRead() may use.
static uint16_t bleTemperature(void) {
  uint32_t rcc_apb2pcenr = RCC->APB2PCENR;
  uint32_t rcc_cfgr0 = RCC->CFGR0;
  uint32_t ctlr1 = ADC1->CTLR1, ctlr2 = ADC1->CTLR2;
  uint32_t rsqr1 = ADC1->RSQR1, rsqr2 = ADC1->RSQR2, rsqr3 = ADC1->RSQR3;
  uint32_t samptr1 = ADC1->SAMPTR1, samptr2 = ADC1->SAMPTR2;
  uint32_t iofr1 = ADC1->IOFR1, iofr2 = ADC1->IOFR2, iofr3 = ADC1->IOFR3, iofr4 = ADC1->IOFR4;
  uint32_t wdhtr = ADC1->WDHTR, wdltr = ADC1->WDLTR, isqr = ADC1->ISQR;

  ADC_InitTypeDef init;
  memset(&init, 0, sizeof(init));  // like WCH's {0}: ADC_StructInit() leaves the PGA and buffer unset
  RCC_APB2PeriphClockCmd(RCC_APB2Periph_ADC1, ENABLE);
  RCC_ADCCLKConfig(RCC_PCLK2_Div8);
  ADC_DeInit(ADC1);
  init.ADC_Mode = ADC_Mode_Independent;
  init.ADC_ScanConvMode = DISABLE;
  init.ADC_ContinuousConvMode = DISABLE;
  init.ADC_ExternalTrigConv = ADC_ExternalTrigConv_None;
  init.ADC_DataAlign = ADC_DataAlign_Right;
  init.ADC_NbrOfChannel = 1;
  ADC_Init(ADC1, &init);
  ADC_Cmd(ADC1, ENABLE);
  ADC_BufferCmd(ADC1, ENABLE);
  ADC_TempSensorVrefintCmd(ENABLE);
  ADC_RegularChannelConfig(ADC1, ADC_Channel_TempSensor, 1, ADC_SampleTime_239Cycles5);
  ADC_SoftwareStartConvCmd(ADC1, ENABLE);
  while (!ADC_GetFlagStatus(ADC1, ADC_FLAG_EOC))
    ;
  uint16_t value = ADC_GetConversionValue(ADC1);
  ADC_DeInit(ADC1);

  RCC->APB2PCENR = rcc_apb2pcenr;
  RCC->CFGR0 = rcc_cfgr0;
  ADC1->CTLR1 = ctlr1;
  ADC1->CTLR2 = ctlr2;
  ADC1->RSQR1 = rsqr1;
  ADC1->RSQR2 = rsqr2;
  ADC1->RSQR3 = rsqr3;
  ADC1->SAMPTR1 = samptr1;
  ADC1->SAMPTR2 = samptr2;
  ADC1->IOFR1 = iofr1;
  ADC1->IOFR2 = iofr2;
  ADC1->IOFR3 = iofr3;
  ADC1->IOFR4 = iofr4;
  ADC1->WDHTR = wdhtr;
  ADC1->WDLTR = wdltr;
  ADC1->ISQR = isqr;
  return value;
}

static uint32_t bleRtcCounter(void) {
  return RTC_GetCounter();
}

// the TMOS timebase: RTC counting at half the 32 kHz clock
static bool bleTimeInit(void) {
  RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR | RCC_APB1Periph_BKP, ENABLE);
  PWR_BackupAccessCmd(ENABLE);
#if defined(ARDUINOBLE_LSE)
  RCC_LSEConfig(RCC_LSE_ON);
  uint32_t start = millis();
  while (RCC_GetFlagStatus(RCC_FLAG_LSERDY) == RESET) {
    if (millis() - start > 2500) {
      return false;
    }
  }
  RCC_RTCCLKConfig(RCC_RTCCLKSource_LSE);
#else
  RCC_LSICmd(ENABLE);
  uint32_t start = millis();
  while (RCC_GetFlagStatus(RCC_FLAG_LSIRDY) == RESET) {
    if (millis() - start > 100) {
      return false;
    }
  }
  RCC_LSEConfig(RCC_LSE_OFF);
  RCC_RTCCLKConfig(RCC_RTCCLKSource_LSI);
#endif
  RCC_RTCCLKCmd(ENABLE);
  RTC_WaitForLastTask();
  RTC_WaitForLastTask();
  RTC_SetPrescaler(1);
  RTC_WaitForLastTask();
  RTC_SetCounter(0);
  RTC_WaitForLastTask();
#if !defined(ARDUINOBLE_LSE)
  bleCalibrateLsi();
#endif

  bleClockConfig_t conf;
  memset(&conf, 0, sizeof(conf));
  conf.ClockAccuracy = BLE_CLOCK_ACCURACY;
  conf.ClockFrequency = BLE_CLOCK_FREQUENCY;
  conf.ClockMaxCount = 0xFFFFFFFF;
  conf.getClockValue = bleRtcCounter;
  return TMOS_TimerInit(&conf) == SUCCESS;
}

// The stack needs the PLL fed by the 32 MHz HSE: with the PLL on the HSI,
// connections come up but no data PDU gets through (no ATT request reaches the
// GATT server; tested on a CH32V208W-R0 at 144 MHz). HSE/4 and the undivided HSI
// both give the PLL 8 MHz, with the same multiplier for every system clock of the
// SDK, so moving the PLL to the HSE keeps all clocks (millis(), baud rates, USB).
static bool bleClockFromHse(void) {
  if (RCC_GetFlagStatus(RCC_FLAG_HSERDY) == RESET) {
    RCC_HSEConfig(RCC_HSE_ON);
    if (RCC_WaitForHSEStartUp() != READY) {
      return false;
    }
  }
  uint32_t cfgr0 = RCC->CFGR0;
  if ((cfgr0 & RCC_SWS) != RCC_SWS_PLL) {
    // the CPU runs directly from the HSI or HSE: nothing to move
    return true;
  }
  if ((cfgr0 & RCC_PLLSRC) == RCC_PLLSRC_HSE) {
    return true;
  }
  __disable_irq();
  // run from the HSI while the PLL is reconfigured (a few microseconds)
  RCC->CFGR0 = (RCC->CFGR0 & ~RCC_SW) | RCC_SW_HSI;
  while ((RCC->CFGR0 & RCC_SWS) != RCC_SWS_HSI)
    ;
  RCC->CTLR &= ~RCC_PLLON;
  while (RCC->CTLR & RCC_PLLRDY)
    ;
  RCC->CFGR0 = (RCC->CFGR0 & ~(RCC_PLLSRC | RCC_PLLXTPRE)) | RCC_PLLSRC_HSE | RCC_PLLXTPRE_HSE;
  RCC->CTLR |= RCC_PLLON;
  while ((RCC->CTLR & RCC_PLLRDY) == 0)
    ;
  RCC->CFGR0 = (RCC->CFGR0 & ~RCC_SW) | RCC_SW_PLL;
  while ((RCC->CFGR0 & RCC_SWS) != RCC_SWS_PLL)
    ;
  __enable_irq();
  return true;
}

static bool bleLibInit(void) {
  g_LLE_IRQLibHandlerLocation = (uint32_t)LLE_IRQLibHandler;

  if (!bleClockFromHse()) {
    return false;
  }
  // 32 MHz crystal: load capacitance and current, as in WCH's HAL
  OSC->HSE_CAL_CTRL &= ~(0x07 << 28);
  OSC->HSE_CAL_CTRL |= 0x03 << 28;
  OSC->HSE_CAL_CTRL |= 3 << 24;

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
  cfg.SNVAddr = ARDUINOBLE_SNV_ADDR;
  cfg.SNVNum = ARDUINOBLE_SNV_NUM;
  cfg.readFlashCB = bleReadFlash;
  cfg.writeFlashCB = bleWriteFlash;
  cfg.ClockFrequency = BLE_CLOCK_FREQUENCY;
  cfg.ClockAccuracy = BLE_CLOCK_ACCURACY;
  // peripheral connections (bits 0-1) and central connections (the bits above).
  // The GATT server keeps per-connection state (indications, prepared writes) for
  // as many connections as the peripheral number, but every connection takes one,
  // also the central role's: 2, for one connection in each role. The glue accepts
  // one central at a time (bleLinkEstablished()).
  cfg.ConnectNumber = 2 | (1 << 2);
  cfg.tsCB = bleTemperature;
#if !defined(ARDUINOBLE_LSE)
  cfg.rcCB = bleCalibrateLsi;
#endif
  FLASH_GetMACAddress(cfg.MacAddr);

  if (BLE_LibInit(&cfg) != SUCCESS) {
    return false;
  }
  RCC_AHBPeriphClockCmd(RCC_AHBPeriph_CRC, ENABLE);
  NVIC_EnableIRQ(BB_IRQn);
  NVIC_EnableIRQ(LLE_IRQn);
  return true;
}

/* connection */

void bleStackDeviceEvent(BLEDeviceEvent event, const BLEDevice &device) {
  if (bleDeviceEventHandlers[event] != NULL) {
    bleDeviceEventHandlers[event](device);
  }
}

BLEDevice bleStackCentral() {
  if (bleConnHandle == GAP_CONNHANDLE_INIT) {
    return BLEDevice();
  }
  return BLEDevice(bleConnAddrType, bleConnAddr);
}

static void bleResetSubscriptions(uint16_t connHandle) {
  for (unsigned int s = 0; s < bleServices.size(); s++) {
    BLELocalService *service = bleServices.get(s);
    for (unsigned int i = 0; i < service->characteristicCount(); i++) {
      BLELocalCharacteristic *c = service->characteristic(i);
      if (c->gattCccTable != NULL) {
        GATTServApp_InitCharCfg(connHandle, (gattCharCfg_t *)c->gattCccTable);
        c->resetCcc();
      }
    }
  }
}

static void bleLinkEstablished(gapRoleEvent_t *pEvent) {
  gapEstLinkReqEvent_t *event = (gapEstLinkReqEvent_t *)pEvent;
  if (event->connRole == GAP_PROFILE_CENTRAL) {
    return;  // a connection of the central role (BLECentral.cpp)
  }
  if (bleConnHandle != GAP_CONNHANDLE_INIT) {
    GAPRole_TerminateLink(event->connectionHandle);
    return;
  }
  bleConnHandle = event->connectionHandle;
  // with room for two peripheral connections the stack would go on advertising
  uint8_t advEnable = FALSE;
  GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(advEnable), &advEnable);
  bleConnAddrType = event->devAddrType;
  memcpy(bleConnAddr, event->devAddr, B_ADDR_LEN);
  bleMtu = ATT_MTU_SIZE;
  bleRssi = 127;
  bleIndicationPending = false;
  tmos_start_task(bleTaskId, EVT_READ_RSSI, MS1_TO_SYSTEM_TIME(RSSI_PERIOD_MS));
  if (bleConnIntervalSet) {
    tmos_start_task(bleTaskId, EVT_PARAM_UPDATE, MS1_TO_SYSTEM_TIME(PARAM_UPDATE_DELAY_MS));
  }
  bleStackDeviceEvent(BLEConnected, bleStackCentral());
}

static void bleLinkTerminated(gapRoleEvent_t *pEvent) {
  gapTerminateLinkEvent_t *event = (gapTerminateLinkEvent_t *)pEvent;
  if (event->connectionHandle != bleConnHandle) {
    return;
  }
  BLEDevice central = bleStackCentral();
  bleResetSubscriptions(bleConnHandle);
  bleConnHandle = GAP_CONNHANDLE_INIT;
  bleIndicationPending = false;
  tmos_stop_task(bleTaskId, EVT_READ_RSSI);
  tmos_stop_task(bleTaskId, EVT_PARAM_UPDATE);
  if (bleAdvertisingWanted) {
    uint8_t enable = TRUE;
    GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(enable), &enable);
  }
  bleStackDeviceEvent(BLEDisconnected, central);
}

static void bleStateChange(gapRole_States_t newState, gapRoleEvent_t *pEvent) {
  switch (newState & GAPROLE_STATE_ADV_MASK) {
    case GAPROLE_STARTED:
      bleRoleStarted = true;
      break;
    case GAPROLE_ADVERTISING:
    case GAPROLE_WAITING:
      if (pEvent->gap.opcode == GAP_LINK_TERMINATED_EVENT) {
        bleLinkTerminated(pEvent);
      }
      break;
    case GAPROLE_CONNECTED:
    case GAPROLE_CONNECTED_ADV:
      if (pEvent->gap.opcode == GAP_LINK_ESTABLISHED_EVENT) {
        bleLinkEstablished(pEvent);
      }
      break;
    default:
      break;
  }
}

static void bleRssiRead(uint16_t connHandle, int8_t rssi) {
  if (connHandle == bleConnHandle) {
    bleRssi = rssi;
  }
}

static void bleParamUpdate(uint16_t connHandle, uint16_t connInterval, uint16_t connSlaveLatency,
                           uint16_t connTimeout) {
  (void)connInterval;
  (void)connSlaveLatency;
  (void)connTimeout;
  if (connHandle == bleConnHandle) {
    bleStackDeviceEvent(BLEConnectionParamsUpdated, bleStackCentral());
  }
}

static gapRolesCBs_t bleRoleCallbacks = {
  bleStateChange,
  bleRssiRead,
  bleParamUpdate,
};

/* pairing and bonding (both roles share WCH's bond manager) */

extern "C" bStatus_t GAP_TerminateAuth(uint16_t connectionHandle, uint8_t reason);

static uint8_t blePairable = YES;
static void (*bleDisplayCode)(uint32_t) = NULL;
static bool (*bleBinaryConfirm)() = NULL;

void bleStackApplyBondParameters(void) {
  uint8_t mode = blePairable == NO ? GAPBOND_PAIRING_MODE_NO_PAIRING : GAPBOND_PAIRING_MODE_WAIT_FOR_REQ;
  // with a display: passkey pairing, where this side shows the code
  uint8_t ioCap = bleDisplayCode ? GAPBOND_IO_CAP_DISPLAY_ONLY : GAPBOND_IO_CAP_NO_INPUT_NO_OUTPUT;
  uint8_t mitm = bleDisplayCode ? TRUE : FALSE;
  uint8_t bonding = TRUE;
  GAPBondMgr_SetParameter(GAPBOND_PERI_PAIRING_MODE, sizeof(mode), &mode);
  GAPBondMgr_SetParameter(GAPBOND_PERI_MITM_PROTECTION, sizeof(mitm), &mitm);
  GAPBondMgr_SetParameter(GAPBOND_PERI_IO_CAPABILITIES, sizeof(ioCap), &ioCap);
  GAPBondMgr_SetParameter(GAPBOND_PERI_BONDING_ENABLED, sizeof(bonding), &bonding);
  GAPBondMgr_SetParameter(GAPBOND_CENT_PAIRING_MODE, sizeof(mode), &mode);
  GAPBondMgr_SetParameter(GAPBOND_CENT_MITM_PROTECTION, sizeof(mitm), &mitm);
  GAPBondMgr_SetParameter(GAPBOND_CENT_IO_CAPABILITIES, sizeof(ioCap), &ioCap);
  GAPBondMgr_SetParameter(GAPBOND_CENT_BONDING_ENABLED, sizeof(bonding), &bonding);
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

bool bleStackPairable(void) {
  return blePairable != NO;
}

static void blePasscode(uint8_t *deviceAddr, uint16_t connHandle, uint8_t uiInputs, uint8_t uiOutputs) {
  (void)deviceAddr;
  if (uiOutputs && bleDisplayCode) {
    uint32_t passkey;
    do {
      bleRandomBytes((uint8_t *)&passkey, sizeof(passkey));
    } while (passkey >= 4294000000u);  // 4294 * 10^6: no bias
    passkey %= 1000000;
    bleDisplayCode(passkey);
    GAPBondMgr_PasscodeRsp(connHandle, SUCCESS, passkey);
  } else if (!uiInputs && !uiOutputs) {
    // Just Works: the stack still asks, for a code of 0
    GAPBondMgr_PasscodeRsp(connHandle, SUCCESS, 0);
  } else {
    // a code to enter: there's no API for that
    GAPBondMgr_PasscodeRsp(connHandle, SMP_PAIRING_FAILED_PASSKEY_ENTRY_FAILED, 0);
  }
}

static void blePairState(uint16_t connHandle, uint8_t state, uint8_t status) {
  // encryption with an existing bond doesn't start a pairing: ONCE and NO
  // still let bonded devices in
  if (state == GAPBOND_PAIRING_STATE_STARTED &&
      (!bleStackPairable() || (bleBinaryConfirm && !bleBinaryConfirm()))) {
    GAP_TerminateAuth(connHandle, SMP_PAIRING_FAILED_UNSPECIFIED);
  }
  if (state == GAPBOND_PAIRING_STATE_COMPLETE && status == SUCCESS && blePairable == ONCE) {
    blePairable = NO;
    bleStackApplyBondParameters();
  }
  bleCentralPairState(connHandle, state, status);
}

static gapBondCBs_t bleBondCallbacks = {
  blePasscode,
  blePairState,
  NULL,  // OOB
};

static void bleLinkDbCallback(uint16_t connHandle, uint8_t changeType) {
  if (connHandle == LOOPBACK_CONNHANDLE) {
    return;
  }
  if (changeType == LINKDB_STATUS_UPDATE_REMOVED ||
      (changeType == LINKDB_STATUS_UPDATE_STATEFLAGS && !linkDB_Up(connHandle))) {
    bleResetSubscriptions(connHandle);
  }
}

/* the TMOS task */

static void bleProcessGattMessage(gattMsgEvent_t *msg) {
  if (bleCentralGattMessage(msg)) {
    return;
  }
  if (msg->method == ATT_MTU_UPDATED_EVENT) {
    if (msg->connHandle == bleConnHandle) {
      bleMtu = msg->msg.mtuEvt.MTU;
    }
  } else if (msg->method == ATT_HANDLE_VALUE_CFM) {
    bleIndicationPending = false;
  }
}

static uint16_t bleProcessEvent(uint8_t taskId, uint16_t events) {
  (void)taskId;
  if (events & SYS_EVENT_MSG) {
    uint8_t *msg = tmos_msg_receive(bleTaskId);
    if (msg != NULL) {
      if (((tmos_event_hdr_t *)msg)->event == GATT_MSG_EVENT) {
        bleProcessGattMessage((gattMsgEvent_t *)msg);
        // frees the payload of responses and notifications (nothing for the others)
        GATT_bm_free(&((gattMsgEvent_t *)msg)->msg, ((gattMsgEvent_t *)msg)->method);
      }
      tmos_msg_deallocate(msg);
    }
    return events ^ SYS_EVENT_MSG;
  }
  if (events & EVT_START_DEVICE) {
    GAPRole_PeripheralStartDevice(bleTaskId, &bleBondCallbacks, &bleRoleCallbacks);
    bleCentralStartDevice();
    return events ^ EVT_START_DEVICE;
  }
  if (events & EVT_READ_RSSI) {
    if (bleConnHandle != GAP_CONNHANDLE_INIT) {
      GAPRole_ReadRssiCmd(bleConnHandle);
      tmos_start_task(bleTaskId, EVT_READ_RSSI, MS1_TO_SYSTEM_TIME(RSSI_PERIOD_MS));
    }
    return events ^ EVT_READ_RSSI;
  }
  if (events & EVT_PARAM_UPDATE) {
    if (bleConnHandle != GAP_CONNHANDLE_INIT) {
      GAPRole_PeripheralConnParamUpdateReq(bleConnHandle, bleConnIntervalMin, bleConnIntervalMax, 0,
                                           bleSupervisionTimeout, bleTaskId);
    }
    return events ^ EVT_PARAM_UPDATE;
  }
  if (events & EVT_CALIBRATION) {
    // RF and LSI calibration, as WCH's HAL does it (< 10 ms)
    BLE_RegInit();
#if !defined(ARDUINOBLE_LSE)
    bleCalibrateLsi();
#endif
    tmos_start_task(bleTaskId, EVT_CALIBRATION, MS1_TO_SYSTEM_TIME(BLE_CALIBRATION_PERIOD_MS));
    return events ^ EVT_CALIBRATION;
  }
  return 0;
}

/* GATT tables */

static bool bleFindAttribute(gattAttribute_t *pAttr, BLELocalService **pService, uint16_t *pIndex) {
  for (unsigned int s = 0; s < bleServices.size(); s++) {
    BLELocalService *service = bleServices.get(s);
    gattAttribute_t *table = (gattAttribute_t *)service->gattTable;
    if (table != NULL && pAttr >= table && pAttr < table + service->gattCount) {
      *pService = service;
      *pIndex = pAttr - table;
      return true;
    }
  }
  return false;
}

static uint8_t bleCopyValue(const uint8_t *value, int length, uint8_t *pValue, uint16_t *pLen,
                            uint16_t offset, uint16_t maxLen) {
  if (offset > length) {
    return ATT_ERR_INVALID_OFFSET;
  }
  uint16_t n = length - offset;
  if (n > maxLen) {
    n = maxLen;
  }
  if (n > 0) {
    memcpy(pValue, value + offset, n);
  }
  *pLen = n;
  return SUCCESS;
}

static uint8_t bleReadAttr(uint16_t connHandle, gattAttribute_t *pAttr, uint8_t *pValue, uint16_t *pLen,
                           uint16_t offset, uint16_t maxLen, uint8_t method) {
  (void)method;
  BLELocalService *service;
  uint16_t index;
  if (!bleFindAttribute(pAttr, &service, &index)) {
    return ATT_ERR_ATTR_NOT_FOUND;
  }
  switch (service->gattKinds[index]) {
    case KIND_CHAR_VALUE: {
      BLELocalCharacteristic *c = (BLELocalCharacteristic *)service->gattOwners[index];
      if (offset == 0) {
        c->readFromCentral();  // BLERead event: the handler may update the value
      }
      return bleCopyValue(c->value(), c->valueLength(), pValue, pLen, offset, maxLen);
    }
    case KIND_DESCRIPTOR: {
      BLELocalDescriptor *d = (BLELocalDescriptor *)service->gattOwners[index];
      return bleCopyValue(d->value(), d->valueSize(), pValue, pLen, offset, maxLen);
    }
    case KIND_CCCD: {
      BLELocalCharacteristic *c = (BLELocalCharacteristic *)service->gattOwners[index];
      uint16_t value = GATTServApp_ReadCharCfg(connHandle, (gattCharCfg_t *)c->gattCccTable);
      uint8_t bytes[2] = {(uint8_t)LO_UINT16(value), (uint8_t)HI_UINT16(value)};
      return bleCopyValue(bytes, 2, pValue, pLen, offset, maxLen);
    }
    default:
      return ATT_ERR_READ_NOT_PERMITTED;
  }
}

static uint8_t bleWriteAttr(uint16_t connHandle, gattAttribute_t *pAttr, uint8_t *pValue, uint16_t len,
                            uint16_t offset, uint8_t method) {
  (void)method;
  BLELocalService *service;
  uint16_t index;
  if (!bleFindAttribute(pAttr, &service, &index)) {
    return ATT_ERR_ATTR_NOT_FOUND;
  }
  switch (service->gattKinds[index]) {
    case KIND_CHAR_VALUE: {
      BLELocalCharacteristic *c = (BLELocalCharacteristic *)service->gattOwners[index];
      return c->writeFromCentral(pValue, len, offset);
    }
    case KIND_CCCD: {
      BLELocalCharacteristic *c = (BLELocalCharacteristic *)service->gattOwners[index];
      if (offset != 0) {
        return ATT_ERR_ATTR_NOT_LONG;
      }
      if (len != 2) {
        return ATT_ERR_INVALID_VALUE_SIZE;
      }
      uint16_t value = BUILD_UINT16(pValue[0], pValue[1]);
      uint16_t valid = ((c->properties() & BLENotify) ? GATT_CLIENT_CFG_NOTIFY : 0) |
                       ((c->properties() & BLEIndicate) ? GATT_CLIENT_CFG_INDICATE : 0);
      if (value & ~valid) {
        return 0xFD;  // Client Characteristic Configuration Descriptor Improperly Configured
      }
      // older GATTServApp versions only accept exactly validCfg (or 0)
      uint8_t status = GATTServApp_ProcessCCCWriteReq(connHandle, pAttr, pValue, len, offset,
                                                      value ? value : valid);
      if (status == SUCCESS) {
        c->cccChanged(GATTServApp_ReadCharCfg(connHandle, (gattCharCfg_t *)c->gattCccTable));
      }
      return status;
    }
    default:
      return ATT_ERR_WRITE_NOT_PERMITTED;
  }
}

static gattServiceCBs_t bleServiceCallbacks = {
  bleReadAttr,
  bleWriteAttr,
  NULL,  // authorization
};

static bool bleRegisterService(BLELocalService *service) {
  if (service->gattTable != NULL) {
    return true;
  }

  uint16_t count = 1;
  for (unsigned int i = 0; i < service->characteristicCount(); i++) {
    BLELocalCharacteristic *c = service->characteristic(i);
    count += 2 + ((c->properties() & (BLENotify | BLEIndicate)) ? 1 : 0) + c->descriptorCount();
  }

  gattAttribute_t *table = (gattAttribute_t *)calloc(count, sizeof(gattAttribute_t));
  BLELocalAttribute **owners = (BLELocalAttribute **)calloc(count, sizeof(BLELocalAttribute *));
  uint8_t *kinds = (uint8_t *)calloc(count, 1);
  gattAttrType_t *serviceType = (gattAttrType_t *)calloc(1, sizeof(gattAttrType_t));
  if (table == NULL || owners == NULL || kinds == NULL || serviceType == NULL) {
    free(table);
    free(owners);
    free(kinds);
    free(serviceType);
    return false;
  }

  serviceType->len = service->uuidData().length();
  serviceType->uuid = service->uuidData().data();

  uint16_t n = 0;
  table[n].type.len = ATT_BT_UUID_SIZE;
  table[n].type.uuid = primaryServiceUUID;
  table[n].permissions = GATT_PERMIT_READ;
  table[n].pValue = (uint8_t *)serviceType;
  kinds[n++] = KIND_SERVICE;

  for (unsigned int i = 0; i < service->characteristicCount(); i++) {
    BLELocalCharacteristic *c = service->characteristic(i);

    // declaration: the stack builds its value from the properties and the next entry
    table[n].type.len = ATT_BT_UUID_SIZE;
    table[n].type.uuid = characterUUID;
    table[n].permissions = GATT_PERMIT_READ;
    table[n].pValue = c->propertiesPtr();
    kinds[n++] = KIND_CHAR_DECL;

    table[n].type.len = c->uuidData().length();
    table[n].type.uuid = c->uuidData().data();
    uint8_t security = 0;  // what reading and writing need
    if (c->permissions() & BLEAuthentication) {
      security = GATT_PERMIT_AUTHEN_READ | GATT_PERMIT_AUTHEN_WRITE;
    } else if (c->permissions() & BLEEncryption) {
      security = GATT_PERMIT_ENCRYPT_READ | GATT_PERMIT_ENCRYPT_WRITE;
    }
    uint8_t readSecurity = security & (GATT_PERMIT_AUTHEN_READ | GATT_PERMIT_ENCRYPT_READ);
    uint8_t writeSecurity = security & (GATT_PERMIT_AUTHEN_WRITE | GATT_PERMIT_ENCRYPT_WRITE);
    table[n].permissions = ((c->properties() & BLERead) ? GATT_PERMIT_READ | readSecurity : 0) |
                           ((c->properties() & (BLEWrite | BLEWriteWithoutResponse)) ? GATT_PERMIT_WRITE | writeSecurity : 0);
    table[n].pValue = (uint8_t *)c->value();
    owners[n] = c;
    c->gattValueAttr = &table[n];
    kinds[n++] = KIND_CHAR_VALUE;

    if (c->properties() & (BLENotify | BLEIndicate)) {
      gattCharCfg_t *ccc = (gattCharCfg_t *)calloc(GATT_MAX_NUM_CONN, sizeof(gattCharCfg_t));
      if (ccc == NULL) {
        return false;  // out of memory while registering: leave the service unregistered
      }
      GATTServApp_InitCharCfg(INVALID_CONNHANDLE, ccc);
      table[n].type.len = ATT_BT_UUID_SIZE;
      table[n].type.uuid = clientCharCfgUUID;
      // subscribing needs the same security as writing
      table[n].permissions = GATT_PERMIT_READ | GATT_PERMIT_WRITE | writeSecurity;
      table[n].pValue = (uint8_t *)ccc;
      owners[n] = c;
      c->gattCccTable = ccc;
      kinds[n++] = KIND_CCCD;
    }

    for (unsigned int d = 0; d < c->descriptorCount(); d++) {
      BLELocalDescriptor *descriptor = c->descriptor(d);
      table[n].type.len = descriptor->uuidData().length();
      table[n].type.uuid = descriptor->uuidData().data();
      table[n].permissions = GATT_PERMIT_READ;
      table[n].pValue = (uint8_t *)descriptor->value();
      owners[n] = descriptor;
      kinds[n++] = KIND_DESCRIPTOR;
    }
  }

  service->gattTable = table;
  service->gattCount = count;
  service->gattOwners = owners;
  service->gattKinds = kinds;
  service->gattServiceType = serviceType;

  if (GATTServApp_RegisterService(table, count, GATT_MAX_ENCRYPT_KEY_SIZE, &bleServiceCallbacks) != SUCCESS) {
    service->gattTable = NULL;
    return false;
  }
  return true;
}

/* notifications and indications */

void bleStackPollOnce(void) {
  if (!bleStarted || blePolling) {
    return;
  }
  blePolling = true;
  TMOS_SystemProcess();
  blePolling = false;
}

void bleStackSendValue(BLELocalCharacteristic *c) {
  if (!bleStarted || bleConnHandle == GAP_CONNHANDLE_INIT || c->gattCccTable == NULL ||
      c->gattValueAttr == NULL) {
    return;
  }
  uint16_t connHandle = bleConnHandle;
  uint16_t ccc = GATTServApp_ReadCharCfg(connHandle, (gattCharCfg_t *)c->gattCccTable);
  if (ccc == 0) {
    return;
  }
  uint16_t handle = ((gattAttribute_t *)c->gattValueAttr)->handle;
  uint16_t len = c->valueLength();
  if (len > bleMtu - 3) {
    len = bleMtu - 3;
  }
  // in an event handler the stack is busy: send once, don't wait
  bool canWait = !blePolling;
  uint8_t opcode = (ccc & GATT_CLIENT_CFG_NOTIFY) ? ATT_HANDLE_VALUE_NOTI : ATT_HANDLE_VALUE_IND;

  if (opcode == ATT_HANDLE_VALUE_IND && canWait) {
    // one indication at a time: wait for the confirmation of the last one
    uint32_t start = millis();
    while (bleIndicationPending && bleConnHandle == connHandle && millis() - start < 1000) {
      bleStackPollOnce();
    }
  }

  uint32_t start = millis();
  for (;;) {
    bStatus_t status;
    if (opcode == ATT_HANDLE_VALUE_NOTI) {
      attHandleValueNoti_t noti;
      noti.handle = handle;
      noti.len = len;
      noti.pValue = (uint8_t *)GATT_bm_alloc(connHandle, ATT_HANDLE_VALUE_NOTI, len, NULL, 0);
      if (noti.pValue == NULL) {
        status = bleNoResources;
      } else {
        memcpy(noti.pValue, c->value(), len);
        status = GATT_Notification(connHandle, &noti, FALSE);
        if (status != SUCCESS) {
          GATT_bm_free((gattMsg_t *)&noti, ATT_HANDLE_VALUE_NOTI);
        }
      }
    } else {
      attHandleValueInd_t ind;
      ind.handle = handle;
      ind.len = len;
      ind.pValue = (uint8_t *)GATT_bm_alloc(connHandle, ATT_HANDLE_VALUE_IND, len, NULL, 0);
      if (ind.pValue == NULL) {
        status = bleNoResources;
      } else {
        memcpy(ind.pValue, c->value(), len);
        bleIndicationPending = true;
        status = GATT_Indication(connHandle, &ind, FALSE, bleTaskId);
        if (status != SUCCESS) {
          bleIndicationPending = false;
          GATT_bm_free((gattMsg_t *)&ind, ATT_HANDLE_VALUE_IND);
        }
      }
    }
    if (status == SUCCESS || !canWait || status == bleNotConnected || bleConnHandle != connHandle ||
        millis() - start > 100) {
      break;
    }
    // TX buffers full: let the stack send, then retry
    bleStackPollOnce();
  }
}

/* the stack */

bool bleStackBegin(void) {
  if (bleStarted) {
    return true;
  }
  if (!bleLibInit()) {
    return false;
  }
  if (!bleTimeInit()) {
    return false;
  }
  if (GAPRole_PeripheralInit() != SUCCESS || GAPRole_CentralInit() != SUCCESS) {
    return false;
  }
  bleTaskId = TMOS_ProcessEventRegister(bleProcessEvent);
  bleCentralInit();

  uint8_t advEnable = FALSE;
  GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(advEnable), &advEnable);
  GAPRole_SetParameter(GAPROLE_MIN_CONN_INTERVAL, sizeof(uint16_t), &bleConnIntervalMin);
  GAPRole_SetParameter(GAPROLE_MAX_CONN_INTERVAL, sizeof(uint16_t), &bleConnIntervalMax);
  GAP_SetParamValue(TGAP_DISC_ADV_INT_MIN, bleAdvInterval);
  GAP_SetParamValue(TGAP_DISC_ADV_INT_MAX, bleAdvInterval);

  // pairing when asked, with bonding
#if !defined(ARDUINOBLE_NO_SECURE_CONNECTIONS)
  bleSecureConnectionsInit();
#endif
  bleStackApplyBondParameters();

  GGS_AddService(GATT_ALL_SERVICES);
  GATTServApp_AddService(GATT_ALL_SERVICES);
  linkDB_Register(bleLinkDbCallback);

  bleStarted = true;

  BLE.setDeviceName(bleDeviceName);
  if (bleAppearanceSet) {
    BLE.setAppearance(bleAppearance);
  }
  for (unsigned int s = 0; s < bleServices.size(); s++) {
    bleRegisterService(bleServices.get(s));
  }

  tmos_set_event(bleTaskId, EVT_START_DEVICE);
  tmos_start_task(bleTaskId, EVT_CALIBRATION, MS1_TO_SYSTEM_TIME(BLE_CALIBRATION_PERIOD_MS));

  // wait for both roles to come up, so that the address is known and advertising
  // and scanning work
  uint32_t start = millis();
  while (!(bleRoleStarted && bleCentralReady()) && millis() - start < 1000) {
    bleStackPollOnce();
  }
  return bleRoleStarted && bleCentralReady();
}

/* the interface for the API classes (BLEStack.h, BLEStackWch.h) */

bool bleStackStarted(void) {
  return bleStarted;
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

gapBondCBs_t *bleStackBondCallbacks(void) {
  return &bleBondCallbacks;
}

bool bleStackConnectionInterval(uint16_t *minimum, uint16_t *maximum, uint16_t *supervisionTimeout) {
  if (!bleConnIntervalSet) {
    return false;
  }
  *minimum = bleConnIntervalMin;
  *maximum = bleConnIntervalMax;
  *supervisionTimeout = bleSupervisionTimeout;
  return true;
}

uint16_t bleStackConnection(const uint8_t address[6]) {
  if (bleConnHandle != GAP_CONNHANDLE_INIT && memcmp(address, bleConnAddr, B_ADDR_LEN) == 0) {
    return bleConnHandle;
  }
  return bleCentralPeerIs(address) ? bleCentralConnection() : BLE_NO_CONNECTION;
}

int bleStackRssi(uint16_t connHandle) {
  if (connHandle == bleConnHandle && connHandle != GAP_CONNHANDLE_INIT) {
    return bleRssi;
  }
  return bleCentralRssi(connHandle);
}

bool bleStackDisconnect(uint16_t connHandle) {
  return connHandle != BLE_NO_CONNECTION && GAPRole_TerminateLink(connHandle) == SUCCESS;
}

String bleStackFormatAddress(const uint8_t address[6]) {
  char str[18];
  snprintf(str, sizeof(str), "%02x:%02x:%02x:%02x:%02x:%02x", address[5], address[4], address[3],
           address[2], address[1], address[0]);
  return String(str);
}

/* BLELocalDevice */

BLELocalDevice::BLELocalDevice() {
  memset(bleDeviceEventHandlers, 0, sizeof(bleDeviceEventHandlers));
  _advertisingData.setFlags(BLEFlagsGeneralDiscoverable | BLEFlagsBREDRNotSupported);
}

int BLELocalDevice::begin() {
  return bleStackBegin() ? 1 : 0;
}

void BLELocalDevice::end() {
  stopAdvertise();
  stopScan();
  disconnect();
}

void BLELocalDevice::poll() {
  // TMOS_SystemProcess() runs one task per call: give pending events a few turns
  for (int i = 0; i < 8; i++) {
    bleStackPollOnce();
  }
}

void BLELocalDevice::poll(unsigned long timeout) {
  uint32_t start = millis();
  do {
    bleStackPollOnce();
  } while (millis() - start < timeout);
}

bool BLELocalDevice::connected() const {
  BLE.poll();
  return bleConnHandle != GAP_CONNHANDLE_INIT || bleCentralConnection() != BLE_NO_CONNECTION;
}

bool BLELocalDevice::disconnect() {
  bool any = false;
  if (bleConnHandle != GAP_CONNHANDLE_INIT) {
    any |= GAPRole_TerminateLink(bleConnHandle) == SUCCESS;
  }
  if (bleCentralConnection() != BLE_NO_CONNECTION) {
    any |= GAPRole_TerminateLink(bleCentralConnection()) == SUCCESS;
  }
  return any;
}

String BLELocalDevice::address() const {
  uint8_t address[B_ADDR_LEN] = {0};
  if (bleStarted) {
    GAPRole_GetParameter(GAPROLE_BD_ADDR, address);
  } else {
    FLASH_GetMACAddress(address);
  }
  return bleStackFormatAddress(address);
}

int BLELocalDevice::rssi() {
  BLEDevice c = central();
  return c ? c.rssi() : 127;
}

bool BLELocalDevice::setAdvertisedServiceUuid(const char *advertisedServiceUuid) {
  return _advertisingData.setAdvertisedServiceUuid(advertisedServiceUuid);
}

bool BLELocalDevice::setAdvertisedService(const BLEService &service) {
  return _advertisingData.setAdvertisedService(service);
}

bool BLELocalDevice::setAdvertisedServiceData(uint16_t uuid, const uint8_t data[], int length) {
  return _advertisingData.setAdvertisedServiceData(uuid, data, length);
}

bool BLELocalDevice::setManufacturerData(const uint8_t manufacturerData[], int manufacturerDataLength) {
  return _advertisingData.setManufacturerData(manufacturerData, manufacturerDataLength);
}

bool BLELocalDevice::setManufacturerData(const uint16_t companyId, const uint8_t manufacturerData[],
                                         int manufacturerDataLength) {
  return _advertisingData.setManufacturerData(companyId, manufacturerData, manufacturerDataLength);
}

bool BLELocalDevice::setLocalName(const char *localName) {
  // like ArduinoBLE: the name goes into the scan response
  return _scanResponseData.setLocalName(localName);
}

void BLELocalDevice::setAdvertisingData(BLEAdvertisingData &advertisingData) {
  _advertisingData.copy(advertisingData);
}

void BLELocalDevice::setScanResponseData(BLEAdvertisingData &scanResponseData) {
  _scanResponseData.copy(scanResponseData);
}

void BLELocalDevice::setDeviceName(const char *deviceName) {
  bleDeviceName = deviceName;
  if (bleStarted) {
    uint8_t name[GAP_DEVICE_NAME_LEN];
    memset(name, 0, sizeof(name));
    size_t len = strlen(deviceName);
    if (len > sizeof(name)) {
      len = sizeof(name);
    }
    memcpy(name, deviceName, len);
    GGS_SetParameter(GGS_DEVICE_NAME_ATT, len, name);
  }
}

void BLELocalDevice::setAppearance(uint16_t appearance) {
  bleAppearance = appearance;
  bleAppearanceSet = true;
  if (bleStarted) {
    GGS_SetParameter(GGS_APPEARANCE_ATT, sizeof(appearance), &appearance);
  }
}

void BLELocalDevice::addService(BLEService &service) {
  BLELocalService *local = service.local();
  if (local == NULL) {
    return;
  }
  for (unsigned int s = 0; s < bleServices.size(); s++) {
    if (bleServices.get(s) == local) {
      return;
    }
  }
  local->retain();  // kept for the lifetime of the stack
  bleServices.add(local);
  if (bleStarted) {
    bleRegisterService(local);
  }
}

int BLELocalDevice::advertise() {
  if (!bleStackBegin()) {
    return 0;
  }
  _advertisingData.updateData();
  _scanResponseData.updateData();

  uint8_t advType = bleConnectable ? GAP_ADTYPE_ADV_IND
                    : (_scanResponseData.dataLength() > 0 ? GAP_ADTYPE_ADV_SCAN_IND
                                                          : GAP_ADTYPE_ADV_NONCONN_IND);
  GAPRole_SetParameter(GAPROLE_ADV_EVENT_TYPE, sizeof(advType), &advType);
  GAPRole_SetParameter(GAPROLE_ADVERT_DATA, _advertisingData.dataLength(), (void *)_advertisingData.data());
  GAPRole_SetParameter(GAPROLE_SCAN_RSP_DATA, _scanResponseData.dataLength(), (void *)_scanResponseData.data());
  GAP_SetParamValue(TGAP_DISC_ADV_INT_MIN, bleAdvInterval);
  GAP_SetParamValue(TGAP_DISC_ADV_INT_MAX, bleAdvInterval);

  bleAdvertisingWanted = true;
  uint8_t enable = TRUE;
  return GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(enable), &enable) == SUCCESS ? 1 : 0;
}

void BLELocalDevice::stopAdvertise() {
  bleAdvertisingWanted = false;
  if (bleStarted) {
    uint8_t enable = FALSE;
    GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(enable), &enable);
  }
}

BLEDevice BLELocalDevice::central() {
  poll();
  return bleStackCentral();
}

void BLELocalDevice::setEventHandler(BLEDeviceEvent event, BLEDeviceEventHandler eventHandler) {
  if (event >= 0 && event < BLEDeviceLastEvent) {
    bleDeviceEventHandlers[event] = eventHandler;
  }
}

void BLELocalDevice::setAdvertisingInterval(uint16_t advertisingInterval) {
  bleAdvInterval = advertisingInterval;
  if (bleStarted) {
    GAP_SetParamValue(TGAP_DISC_ADV_INT_MIN, bleAdvInterval);
    GAP_SetParamValue(TGAP_DISC_ADV_INT_MAX, bleAdvInterval);
  }
}

void BLELocalDevice::setConnectionInterval(uint16_t minimumConnectionInterval, uint16_t maximumConnectionInterval) {
  bleConnIntervalMin = minimumConnectionInterval;
  bleConnIntervalMax = maximumConnectionInterval;
  bleConnIntervalSet = true;
  if (bleStarted) {
    GAPRole_SetParameter(GAPROLE_MIN_CONN_INTERVAL, sizeof(uint16_t), &bleConnIntervalMin);
    GAPRole_SetParameter(GAPROLE_MAX_CONN_INTERVAL, sizeof(uint16_t), &bleConnIntervalMax);
    if (bleConnHandle != GAP_CONNHANDLE_INIT) {
      tmos_set_event(bleTaskId, EVT_PARAM_UPDATE);
    }
  }
}

void BLELocalDevice::setSupervisionTimeout(uint16_t supervisionTimeout) {
  bleSupervisionTimeout = supervisionTimeout;
}

void BLELocalDevice::setConnectable(bool connectable) {
  bleConnectable = connectable;
}

void BLELocalDevice::setPairable(uint8_t pairable) {
  blePairable = pairable > ONCE ? (uint8_t)YES : pairable;
  if (bleStarted) {
    bleStackApplyBondParameters();
  }
}

bool BLELocalDevice::pairable() {
  return blePairable != NO;
}

bool BLELocalDevice::paired() {
  poll();
  uint16_t central = bleCentralConnection();
  return (bleConnHandle != GAP_CONNHANDLE_INIT && linkDB_State(bleConnHandle, LINK_ENCRYPTED)) ||
         (central != BLE_NO_CONNECTION && linkDB_State(central, LINK_ENCRYPTED));
}

void BLELocalDevice::setDisplayCode(void (*displayCode)(uint32_t confirmationCode)) {
  bleDisplayCode = displayCode;
  if (bleStarted) {
    bleStackApplyBondParameters();
  }
}

void BLELocalDevice::setBinaryConfirmPairing(bool (*binaryConfirmPairing)()) {
  bleBinaryConfirm = binaryConfirmPairing;
}

void BLELocalDevice::setStoreIRK(int (*storeIRK)(uint8_t *address, uint8_t *IRK)) {
  (void)storeIRK;
}

void BLELocalDevice::setGetIRKs(int (*getIRKs)(uint8_t *nIRKs, uint8_t **BADDR_type, uint8_t ***BADDRs,
                                               uint8_t ***IRKs)) {
  (void)getIRKs;
}

void BLELocalDevice::setStoreLTK(int (*storeLTK)(uint8_t *, uint8_t *)) {
  (void)storeLTK;
}

void BLELocalDevice::setGetLTK(int (*getLTK)(uint8_t *, uint8_t *)) {
  (void)getLTK;
}

void BLELocalDevice::clearBonds() {
  if (bleStackBegin()) {
    GAPBondMgr_SetParameter(GAPBOND_ERASE_ALLBONDS, 0, NULL);
  }
}

void BLELocalDevice::setTxPower(int dBm) {
  static const struct {
    int8_t dBm;
    uint8_t level;
  } levels[] = {
    {7, LL_TX_POWEER_7_DBM},   {6, LL_TX_POWEER_6_DBM},   {5, LL_TX_POWEER_5_DBM},
    {4, LL_TX_POWEER_4_DBM},   {3, LL_TX_POWEER_3_DBM},   {2, LL_TX_POWEER_2_DBM},
    {1, LL_TX_POWEER_1_DBM},   {0, LL_TX_POWEER_0_DBM},   {-3, LL_TX_POWEER_MINUS_3_DBM},
    {-5, LL_TX_POWEER_MINUS_5_DBM}, {-10, LL_TX_POWEER_MINUS_10_DBM}, {-18, LL_TX_POWEER_MINUS_18_DBM},
  };
  uint8_t level = LL_TX_POWEER_MINUS_18_DBM;
  for (unsigned int i = 0; i < sizeof(levels) / sizeof(levels[0]); i++) {
    if (dBm >= levels[i].dBm) {
      level = levels[i].level;
      break;
    }
  }
  bleTxPower = level;
  if (bleStarted) {
    LL_SetTxPowerLevel(level);
  }
}

// called by the core after every loop()
extern "C" void CH32_BLE_Task(void) {
  BLE.poll();
}

static BLELocalDevice bleLocalDevice;
BLELocalDevice &BLE = bleLocalDevice;

#endif  // CH32V20x_D8W
