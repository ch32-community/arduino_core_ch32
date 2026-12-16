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




// Digital PinName array
const PinName digitalPin[] = {
  PA_0,   // D0/A0   pin 9
  PA_1,   // D1/A1   pin 10
  PA_2,   // D2/A2   pin 11
  PA_3,   // D3/A3   pin 12
  PA_4,   // D4/A4   pin 15
  PA_5,   // D5/A5   pin 16
  PA_6,   // D6/A6   pin 13
  PA_7,   // D7/A7   pin 17
  PA_8,   // D8      pin 24
  PA_9,   // D9      pin 25
  PA_10,  // D10     pin 26
  PA_11,  // D11     pin 27
  PA_12,  // D12     pin 28, shared with PA13
  PA_13,  // D13     pin 28 (SWDIO)
  PA_14,  // D14     pin 1 (SWCLK)
  PB_0,   // D15/A8  pin 14
  PB_1,   // D16/A9  pin 20
  PB_5,   // D17     pin 1, shared with PA14
  PB_6,   // D18     pin 2
  PB_7,   // D19     pin 3
  PB_8,   // D20     pin 5
  PB_10,  // D21     pin 18
  PB_11,  // D22     pin 19
  PB_12,  // D23     pin 20, shared with PB1
  PB_13,  // D24     pin 21
  PB_14,  // D25     pin 22
  PB_15   // D26     pin 23
};

// Analog (Ax) pin number array
const uint32_t analogInputPin[] = {
  0,  // A0,  PA0
  1,  // A1,  PA1
  2,  // A2,  PA2
  3,  // A3,  PA3
  4,  // A4,  PA4
  5,  // A5,  PA5
  6,  // A6,  PA6
  7,  // A7,  PA7
  15, // A8,  PB0
  16  // A9,  PB1
};



