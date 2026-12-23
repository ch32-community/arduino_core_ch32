/*
  ArduinoBLE on WCH's BLE stack: the supported chips

  Defines ARDUINOBLE_WCH on a chip with WCH's BLE stack, and the chip family.
  Includes nothing: the WCH files test ARDUINOBLE_WCH before they include
  anything else, so that they compile to nothing on other chips.

  A new chip family:

  - its macro and ARDUINOBLE_WCH here
  - the stack's header (WCH's EVT: EXAM/BLE/LIB) in BLEStackWch.h
  - the stack (libXXXBLE.a) as src/<build.mcu>/libwchble.a, the folder that
    library.properties' precompiled=true takes for the chip's core
  - the chip's part, BLEChipWch_<family>.cpp: the functions under
    "BLEChipWch_<family>.cpp" in BLEStackWch.h
*/

#ifndef _BLE_CHIP_WCH_H_
#define _BLE_CHIP_WCH_H_

#if defined(ARDUINO_ARCH_CH32) && defined(CH32V20x_D8W)
// CH32V208: libwchble V1.4 (CH32V20x EVT V2.5)
#define ARDUINOBLE_WCH 1
#define ARDUINOBLE_WCH_V20X 1
#define ARDUINOBLE_WCH_BLE5_QUEUE 4  // BLEWch's BLE 5 reports (BLEWch5.cpp)
#endif

#endif
