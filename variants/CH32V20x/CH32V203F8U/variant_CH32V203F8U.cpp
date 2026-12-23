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
  PA_0,   // D0/A0 WKUP T2C1
  PA_1,   // D1/A1 T2C2
  PA_2,   // D2/A2 TX2 T2C3
  PA_3,   // D3/A3 RX2 T2C4
  PA_4,   // D4/A4 SPI1_NSS 
  PA_5,   // D5/A5 SPI1_SCK
  PA_6,   // D6/A6 SPI1_MISO T3C1
  PA_7,   // D7/A7 SPI1_MOSI T3C2
  PA_8,   // D8  MCO T1C1 
  PA_9,   // D9  TX1 T1C2
  PA_10,  // D10 RX1 T1C3
  PA_11,  // D11 UDM T1C4
  PA_12,  // D12 UDP 
  PA_13,  // D13 SWDIO
  PA_14,  // D14 SWCLK
  NC, // PA_15,  // D15
  PB_0,   // D16/A8 TX4 T3C3 
  PB_1,   // D17/A9 RX4 T3C4
/*
  PB_2,   // D18
  PB_3,   // D19
  PB_4,   // D20
  PB_5,   // D21
  PB_6,   // D22
  PB_7,   // D23
  PB_8,   // D24
  PB_9,   // D25
*/
  PB_10,  // D18  I2C2_SDA TX3 //D26
  PB_11,  // D19  I2C2_SCL RX3 //D27
//  PB_12,  // D28
//  PB_13,  // D29
  PB_14,  // D20 SPI2_MISO T1C2N //D30
  PB_15,  // D21 SPI2_MOSI T1C3N //D31
/*
  PC_13,  // D32
  PC_14,  // D33
  PC_15,  // D34
  PD_0,   // D35
  PD_1    // D36
*/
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
  16, // A8,  PB0
  17  // A9,  PB1
};



