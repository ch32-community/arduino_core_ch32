/*
  ArduinoBLE for the CH32V208

  The API of the ArduinoBLE library (https://github.com/arduino-libraries/ArduinoBLE),
  implemented on top of WCH's BLE stack (libwchble.a, V1.4). The stack has no HCI
  transport, so ArduinoBLE's own host can't be used; this library maps the API to
  WCH's GAPRole/GATTServApp interface instead.

  Supported: the peripheral role (advertising, GATT server with services,
  characteristics and descriptors, read/write/notify/indicate, event handlers).
  Not supported yet: the central role (scan, connect, discover attributes).

  This library is free software; you can redistribute it and/or modify it under the
  terms of the GNU Lesser General Public License as published by the Free Software
  Foundation; either version 2.1 of the License, or (at your option) any later version.
*/

#ifndef _ARDUINO_BLE_H_
#define _ARDUINO_BLE_H_

#if !defined(CH32V20x_D8W)
#error "ArduinoBLE: only the CH32V208 has a BLE radio. Select a CH32V208 board."
#endif

#include "BLELocalDevice.h"
#include "BLEProperty.h"
#include "BLEStringCharacteristic.h"
#include "BLETypedCharacteristics.h"

#endif
