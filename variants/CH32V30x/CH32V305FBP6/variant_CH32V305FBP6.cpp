/**
 *******************************************************************************
 * Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
 * All rights reserved.
 *
 * This software component is licensed by WCH under BSD 3-Clause license,
 * the "License"; You may not use this file except in compliance with the
 * License. You may obtain a copy of the License at:
 *                        opensource.org/licenses/BSD-3-Clause
 *
 *******************************************************************************
 */

#include "pins_arduino.h"


// Digital PinName array. Some GPIOs share a package pin (see README.md):
// PA1 + PA5 (pin 2), PA8 + PC9 (pin 12), PA9 + PA13/SWDIO (pin 13).
const PinName digitalPin[] = {

  // --- PORT A ---

  PA_1,   // D0/A0,  pin 2: ADC1, TIM2_CH2 (shares the pin with PA5)
  PA_5,   // D1/A1,  pin 2: ADC5, DAC_OUT2 (shares the pin with PA1)
  PA_8,   // D2,     pin 12: TIM1_CH1, USART1_RX (remap) (shares the pin with PC9)
  PA_9,   // D3,     pin 13: TIM1_CH2 (shares the pin with PA13/SWDIO)

  // --- PORT B ---

  PB_6,   // D4,     pin 16: I2C1_SCL, TIM4_CH1, USART1_TX (remap), USB DM
  PB_7,   // D5,     pin 17: I2C1_SDA, TIM4_CH2, USART1_RX (remap), USB DP
  PB_10,  // D6,     pin 3:  USART3_TX, I2C2_SCL
  PB_11,  // D7,     pin 4:  USART3_RX, I2C2_SDA
  PB_12,  // D8,     pin 5:  SPI2_NSS
  PB_13,  // D9,     pin 6:  SPI2_SCK, TIM1_CH1N
  PB_14,  // D10,    pin 7:  SPI2_MISO, TIM1_CH2N
  PB_15,  // D11,    pin 8:  SPI2_MOSI, TIM1_CH3N, USART1_TX (remap)

  // --- PORT C ---

  PC_6,   // D12,    pin 9:  TIM8_CH1
  PC_7,   // D13,    pin 10: TIM8_CH2
  PC_8,   // D14,    pin 11: TIM8_CH3
  PC_9    // D15,    pin 12: TIM8_CH4 (shares the pin with PA8)
};
static_assert(sizeof(digitalPin) / sizeof(digitalPin[0]) == NUM_DIGITAL_PINS,
              "V305FB digital pin count must match NUM_DIGITAL_PINS");

// Analog (Ax) pin number array
const uint32_t analogInputPin[] = {
  0,  // A0,  PA1
  1   // A1,  PA5
};
