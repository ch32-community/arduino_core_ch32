/*
  ArduinoBLE on WCH's BLE stack: the CH32V208 (libwchble V1.4)

  From WCH's HAL in the EVT (EVT/EXAM/BLE: HAL/MCU.c, HAL/RTC.c):

  - the system clock from the 32 MHz crystal (HSE), checked at compile time
  - the radio interrupts BB and LLE (LLE via ble_task_scheduler.S in the stack)
  - bonding storage (SNV) at the end of the flash
  - TMOS timebase: the RTC, clocked by the LSI (calibrated) or the LSE
  - entropy: the jitter of the LSI against the system clock

  The functions are described in BLEStackWch.h.
*/

#include "utility/wch/BLEChipWch.h"

#if defined(ARDUINOBLE_WCH_V20X)

#include <string.h>

#include "utility/wch/BLEStackWch.h"

/* Configuration, can be overridden with -D build flags */

// bonding storage: 3 blocks of 512 bytes near the end of the 480 KB flash,
// behind the 448 KB the linker uses for code
#ifndef ARDUINOBLE_SNV_ADDR
#define ARDUINOBLE_SNV_ADDR 0x08077800
#endif
#ifndef ARDUINOBLE_SNV_NUM
#define ARDUINOBLE_SNV_NUM 3
#endif
// The stack uses all but the last 64 bytes of a block for one bond, which needs
// about 200 with all its keys: in its default blocks of 256 bytes the last ones
// are dropped without an error (a central then can't encrypt with the bond).
#define BLE_SNV_BLOCK 512
// -DARDUINOBLE_LSE: use a 32.768 kHz crystal on PC14/PC15 instead of the LSI
#if defined(ARDUINOBLE_LSE)
#define BLE_CLOCK_FREQUENCY (32768 / 2)
#define BLE_CLOCK_ACCURACY  50
#else
#define BLE_CLOCK_FREQUENCY (CAB_LSIFQ / 2)
#define BLE_CLOCK_ACCURACY  1000
#endif

// The stack needs the system clock from the 32 MHz HSE: with the PLL on the HSI,
// connections come up but no data PDU gets through (no ATT request reaches the
// GATT server; tested on a CH32V208W-R0 at 144 MHz). The clock is not switched at
// run time (that would pull it from under USB and the peripherals): the sketch
// must be built for the HSE.
#if !defined(SYSCLK_FREQ_HSE) && !defined(SYSCLK_FREQ_48MHz_HSE) && !defined(SYSCLK_FREQ_56MHz_HSE) && \
    !defined(SYSCLK_FREQ_72MHz_HSE) && !defined(SYSCLK_FREQ_96MHz_HSE) && !defined(SYSCLK_FREQ_120MHz_HSE) && \
    !defined(SYSCLK_FREQ_144MHz_HSE)
#error "ArduinoBLE on the CH32V208 needs the external 32 MHz crystal as clock source: select an \"External\" clock in Tools > Clock select (Arduino IDE), or set board_build.clock_source = hse+pll (PlatformIO)"
#endif

extern "C" {
uint32_t g_LLE_IRQLibHandlerLocation;  // used by ble_task_scheduler.o

// LLE_IRQHandler and the ecall handlers come from ble_task_scheduler.o in
// libwchble.a. The core has weak defaults for them, and weak definitions don't
// pull an object out of an archive: this strong reference does.
void LLE_IRQHandler(void);
}
__attribute__((used)) static void (*const bleKeepScheduler)(void) = LLE_IRQHandler;

extern "C" void BB_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
extern "C" void BB_IRQHandler(void) {
  BB_IRQLibHandler();
}

/* interrupts: QingKe's gintenr (0x800), as the sketch runs in user mode, where
   mstatus isn't accessible */

uint32_t bleChipIrqOff(void) {
  uint32_t gintenr;
  __asm__ volatile("csrrc %0, 0x800, %1" : "=r"(gintenr) : "r"(0x88));
  return gintenr;
}

void bleChipIrqRestore(uint32_t state) {
  __asm__ volatile("csrs 0x800, %0" : : "r"(state & 0x88));
}

/* bonding storage */

static uint32_t bleReadFlash(uint32_t addr, uint32_t num, uint32_t *pBuf) {
  memcpy(pBuf, (const void *)addr, num * 4);
  return 0;
}

// Writes one 256 byte page of bonding data, like WCH's FLASH_*_Fast() functions. While the flash is unlocked for fast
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

__attribute__((section(".highcode"), noinline)) static void bleWriteFlashPage(uint32_t addr,
                                                                             const uint32_t *pBuf) {
  // interrupts off (inline: bleChipIrqOff() is in the slow part of the flash)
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
}

// num: 32-bit words, the stack writes whole blocks
static uint32_t bleWriteFlash(uint32_t addr, uint32_t num, uint32_t *pBuf) {
  for (uint32_t i = 0; i < num; i += 64) {
    bleWriteFlashPage(addr + i * 4, pBuf + i);
  }
  return 0;
}

/* clocks and calibration */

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
  // The RTC clock source can only be selected once: RCC_RTCCLKConfig() ORs it in,
  // and LSE | LSI would be HSE / 128. If an earlier program (no power loss since)
  // selected another source, reset the backup domain first. That also clears
  // LSEON, the RTC and the backup registers, so only then.
#if defined(ARDUINOBLE_LSE)
  const uint32_t rtcSource = RCC_RTCCLKSource_LSE;
#else
  const uint32_t rtcSource = RCC_RTCCLKSource_LSI;
#endif
  uint32_t selected = RCC->BDCTLR & RCC_RTCSEL;
  if (selected != 0 && selected != rtcSource) {
    RCC_BackupResetCmd(ENABLE);
    RCC_BackupResetCmd(DISABLE);
  }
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

/* the stack */

void bleChipMacAddress(uint8_t addr[6]) {
  FLASH_GetMACAddress(addr);
}

bool bleChipConfigure(bleConfig_t *cfg) {
  if (RCC_GetFlagStatus(RCC_FLAG_HSERDY) == RESET) {
    // SystemInit() fell back to the HSI: no crystal
    return false;
  }
  // 32 MHz crystal: load capacitance and current, as in WCH's HAL
  OSC->HSE_CAL_CTRL &= ~(0x07 << 28);
  OSC->HSE_CAL_CTRL |= 0x03 << 28;
  OSC->HSE_CAL_CTRL |= 3 << 24;

  g_LLE_IRQLibHandlerLocation = (uint32_t)LLE_IRQLibHandler;

  cfg->SNVAddr = ARDUINOBLE_SNV_ADDR;
  cfg->SNVBlock = BLE_SNV_BLOCK;
  cfg->SNVNum = ARDUINOBLE_SNV_NUM;
  cfg->readFlashCB = bleReadFlash;
  cfg->writeFlashCB = bleWriteFlash;
  cfg->ClockFrequency = BLE_CLOCK_FREQUENCY;
  cfg->ClockAccuracy = BLE_CLOCK_ACCURACY;
  cfg->tsCB = bleTemperature;
#if !defined(ARDUINOBLE_LSE)
  cfg->rcCB = bleCalibrateLsi;
#endif
  bleChipMacAddress(cfg->MacAddr);
  return true;
}

bool bleChipStart(void) {
  RCC_AHBPeriphClockCmd(RCC_AHBPeriph_CRC, ENABLE);
  NVIC_EnableIRQ(BB_IRQn);
  NVIC_EnableIRQ(LLE_IRQn);
  return bleTimeInit();
}

void bleChipCalibrate(void) {
  // RF and LSI calibration, as WCH's HAL does it (< 10 ms)
  BLE_RegInit();
#if !defined(ARDUINOBLE_LSE)
  bleCalibrateLsi();
#endif
}

uint8_t bleChipTxPowerLevel(int dBm, int8_t *actualDbm) {
  static const struct {
    int8_t dBm;
    uint8_t level;
  } levels[] = {
    {7, LL_TX_POWEER_7_DBM},   {6, LL_TX_POWEER_6_DBM},   {5, LL_TX_POWEER_5_DBM},
    {4, LL_TX_POWEER_4_DBM},   {3, LL_TX_POWEER_3_DBM},   {2, LL_TX_POWEER_2_DBM},
    {1, LL_TX_POWEER_1_DBM},   {0, LL_TX_POWEER_0_DBM},   {-3, LL_TX_POWEER_MINUS_3_DBM},
    {-5, LL_TX_POWEER_MINUS_5_DBM}, {-10, LL_TX_POWEER_MINUS_10_DBM}, {-18, LL_TX_POWEER_MINUS_18_DBM},
  };
  unsigned int chosen = sizeof(levels) / sizeof(levels[0]) - 1;  // the lowest
  for (unsigned int i = 0; i < sizeof(levels) / sizeof(levels[0]); i++) {
    if (dBm >= levels[i].dBm) {
      chosen = i;
      break;
    }
  }
  *actualDbm = levels[chosen].dBm;
  return levels[chosen].level;
}

/* entropy

   The LSI calibration counter: system clock cycles over two LSI periods, about
   94 us per sample, spread over about 30 cycles (CH32V208W at 144 MHz); counted
   as 2 bits per sample, conservatively. The reference manual describes an RNG
   for the whole CH32V20x family, but on a CH32V208W its clock enable
   (RCC_AHBPCENR bit 9) and clock source (RCC_CFGR2 bit 19) can't be set and its
   registers at 0x40023C00 read 0. */

// (the first two values are stale)
void bleChipEntropy(uint16_t *samples, int count) {
  bool lsiOff = RCC_GetFlagStatus(RCC_FLAG_LSIRDY) == RESET;  // with the LSE, or before the RTC runs
  if (lsiOff) {
    RCC_LSICmd(ENABLE);
    while (RCC_GetFlagStatus(RCC_FLAG_LSIRDY) == RESET) {
    }
  }
  uint8_t cfg = OSC->LSI32K_CAL_CFG, ctrl = OSC->LSI32K_CAL_CTRL;
  OSC->LSI32K_CAL_CFG = cfg & ~RB_OSC_CNT_VLU;
  for (int i = -2; i < count; i++) {
    OSC->LSI32K_CAL_CTRL &= ~RB_OSC_CAL_EN;
    OSC->LSI32K_CAL_CTRL |= RB_OSC_CAL_EN;
    OSC->LSI32K_CAL_STATR |= RB_OSC_CAL_IF_END;
    OSC->LSI32K_CAL_STATR |= RB_OSC_CAL_CNT_OV;
    while (!(OSC->LSI32K_CAL_STATR & RB_OSC_CAL_IF_END)) {
    }
    if (i >= 0) {
      samples[i] = OSC->LSI32K_CAL_STATR & RB_OSC_CAL_CNT;
    }
  }
  OSC->LSI32K_CAL_CFG = cfg;
  OSC->LSI32K_CAL_CTRL = ctrl;
  if (lsiOff) {
    RCC_LSICmd(DISABLE);
  }
}

void bleChipUniqueValues(uint32_t values[4]) {
  memcpy(values, (const void *)0x1FFFF7E8, 12);  // unique ID
  values[3] = SysTick->CNT;
}

#endif  // ARDUINOBLE_WCH_V20X
