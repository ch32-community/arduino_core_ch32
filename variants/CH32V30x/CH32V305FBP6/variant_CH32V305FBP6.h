/*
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
#pragma once

/* ENABLE Peripherals */
#define                         ADC_MODULE_ENABLED
#define                         UART_MODULE_ENABLED
#define                         DAC_MODULE_ENABLED
#define                         SPI_MODULE_ENABLED
#define                         I2C_MODULE_ENABLED
#define                         TIM_MODULE_ENABLED

/* CH32V305FBP6 (TSSOP20) on the WCH CH32V305F-R0 EVT board.
   Only 16 GPIOs are bonded out. PA13/PA14 (SWD) and PD0/PD1 (8 MHz HSE
   crystal) are not listed. Some GPIOs share a package pin (see README.md):
   PA1 + PA5 (pin 2), PA8 + PC9 (pin 12), PA9 + PA13/SWDIO (pin 13).
   Only drive one GPIO of a shared pin. */
#define PA1                     0       // pin 2, A0
#define PA5                     1       // pin 2, A1
#define PA8                     2       // pin 12
#define PA9                     3       // pin 13 (SWDIO)
#define PB6                     4
#define PB7                     5
#define PB10                    6
#define PB11                    7
#define PB12                    8
#define PB13                    9
#define PB14                    10
#define PB15                    11
#define PC6                     12
#define PC7                     13
#define PC8                     14
#define PC9                     15      // pin 12


// Alternate pins number
#define PA1_ALT1                (PA1  | ALT1)
#define PA5_ALT1                (PA5  | ALT1)

#define PA5_ALT2                (PA5  | ALT2) //for DAC_Channel2


#define NUM_DIGITAL_PINS        16
#define NUM_ANALOG_INPUTS       2
#define ADC_RESOLUTION          12


// On-board LED pin number
// The board's two user LEDs are not wired to the chip: connect them to I/O
// pins with jumper wires (Zephyr uses PB6/PB7, active low).
#ifndef LED_BUILTIN
  #define LED_BUILTIN           PNUM_NOT_DEFINED
#endif


// On-board user button
#ifndef USER_BTN
  #define USER_BTN              PNUM_NOT_DEFINED
#endif

// SPI definitions: SPI2 (SPI1 has no MISO/MOSI pins on this package)
#ifndef PIN_SPI_SS
  #define PIN_SPI_SS            PB12
#endif
#ifndef PIN_SPI_SS1
  #define PIN_SPI_SS1           PNUM_NOT_DEFINED
#endif
#ifndef PIN_SPI_SS2
  #define PIN_SPI_SS2           PNUM_NOT_DEFINED
#endif
#ifndef PIN_SPI_SS3
  #define PIN_SPI_SS3           PNUM_NOT_DEFINED
#endif

#ifndef PIN_SPI_MOSI
  #define PIN_SPI_MOSI          PB15
#endif
#ifndef PIN_SPI_MISO
  #define PIN_SPI_MISO          PB14
#endif
#ifndef PIN_SPI_SCK
  #define PIN_SPI_SCK           PB13
#endif

// I2C definitions: I2C1 on PB6/PB7, as PB10/PB11 carry Serial (USART3).
// I2C2 on PB10/PB11 can be selected with Wire.setSDA(PB11); Wire.setSCL(PB10);
#ifndef PIN_WIRE_SDA
  #define PIN_WIRE_SDA          PB7
#endif
#ifndef PIN_WIRE_SCL
  #define PIN_WIRE_SCL          PB6
#endif

// Timer Definitions
// Use TIM6/TIM7 when possible as servo and tone don't need GPIO output pin
#ifndef TIMER_TONE
  #define TIMER_TONE            TIM3
#endif
#ifndef TIMER_SERVO
  #define TIMER_SERVO           TIM2
#endif


// UART Definitions
// CH32V305FBP6 (TSSOP20): only USART1 (remapped) and USART3 have pins, so
// only Serial1 and Serial3. Serial is Serial3 on PB10/PB11, the console port
// of the CH32V305F-R0 board.
//    RX: PB11=RX3, PA8=RX1 (or PB7)
//    TX: PB10=TX3, PB15=TX1 (or PB6)
#ifndef BOARD_DEFAULT_SERIAL
  #define BOARD_DEFAULT_SERIAL 3
#endif
#if defined(SERIAL_UART_INSTANCE) && (SERIAL_UART_INSTANCE == 2 || SERIAL_UART_INSTANCE > 3)
  #error "CH32V305FBP6 only supports Serial1 and Serial3"
#endif
#if defined(CFG_TUD_WCH_USBIP_USBFS) && CFG_TUD_WCH_USBIP_USBFS
  // USBFS is on PA11/PA12, which the TSSOP20 package does not have. Both USB sockets
  // of the board are wired to PB6/PB7, the USBHS port.
  #error "CH32V305FBP6 has no USBFS pins: select Tools > USB support > Adafruit TinyUSB with USBHS"
#endif

// Default pins for each hardware serial port.
#ifndef PIN_SERIAL1_RX
  #define PIN_SERIAL1_RX     PA8   /* UART1 RX (remap 2); PB7 with remap 1 */
#endif
#ifndef PIN_SERIAL1_TX
  #define PIN_SERIAL1_TX     PB15  /* UART1 TX (remap 2); PB6 with remap 1 */
#endif

#ifndef PIN_SERIAL3_RX
  #define PIN_SERIAL3_RX     PB11  /* UART3 default RX pin */
#endif
#ifndef PIN_SERIAL3_TX
  #define PIN_SERIAL3_TX     PB10  /* UART3 default TX pin */
#endif



/*----------------------------------------------------------------------------
 *        Arduino objects - C++ only
 *----------------------------------------------------------------------------*/

#ifdef __cplusplus
  // These serial port names are intended to allow libraries and architecture-neutral
  // sketches to automatically default to the correct port name for a particular type
  // of use.  For example, a GPS module would normally connect to SERIAL_PORT_HARDWARE_OPEN,
  // the first hardware serial port whose RX/TX pins are not dedicated to another use.
  //
  // SERIAL_PORT_MONITOR        Port which normally prints to the Arduino Serial Monitor
  //
  // SERIAL_PORT_USBVIRTUAL     Port which is USB virtual serial
  //
  // SERIAL_PORT_LINUXBRIDGE    Port which connects to a Linux system via Bridge library
  //
  // SERIAL_PORT_HARDWARE       Hardware serial port, physical RX & TX pins.
  //
  // SERIAL_PORT_HARDWARE_OPEN  Hardware serial ports which are open for use.  Their RX & TX
  //                            pins are NOT connected to anything by default.
  #ifndef SERIAL_PORT_MONITOR
    #define SERIAL_PORT_MONITOR   Serial
  #endif
  #ifndef SERIAL_PORT_HARDWARE
    #define SERIAL_PORT_HARDWARE  Serial
  #endif
#endif
