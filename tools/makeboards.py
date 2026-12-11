#!/usr/bin/env python3
"""Generate boards.txt.

    python tools/makeboards.py           write boards.txt
    python tools/makeboards.py --check   exit 1 if boards.txt is not what this script generates

Add a board to the "pnums" of its series in board_list. The upload, clock,
optimization, debug, runtime library and USB menus are generated; menus that
are written by hand (serial and pinmap selection, peripheral options, the
CH32V4x7 boards) are kept verbatim in RAW, in the order given by "sections".
"""
import argparse
import difflib
import sys
from pathlib import Path

BOARDS_TXT = Path(__file__).resolve().parents[1] / "boards.txt"

# mcu: march, mabi, ch_extra_lib
mcu_list = {
    'QingKe-V2A': {'march': 'rv32ecxw', 'mabi': 'ilp32e', 'ch_extra_lib': '-lprintf'},
    'QingKe-V2C': {'march': 'rv32ecxw_zmmul', 'mabi': 'ilp32e', 'ch_extra_lib': '-lprintf'},
    'QingKe-V3A': {'march': 'rv32imac', 'mabi': 'ilp32', 'ch_extra_lib': '-lprintf'},
    'QingKe-V4B': {'march': 'rv32imacxw', 'mabi': 'ilp32', 'ch_extra_lib': '-lprintf'},
    'QingKe-V4C': {'march': 'rv32imacxw', 'mabi': 'ilp32', 'ch_extra_lib': '-lprintf'},
    'QingKe-V4F': {'march': 'rv32imafcxw', 'mabi': 'ilp32f', 'ch_extra_lib': '-lprintfloat'},
}

usb_list = {
    'tinyusb_usbd': {
        'name': 'Adafruit TinyUSB with USBD',
        'usb_flags': '-DUSBCON -DUSE_TINYUSB -DCFG_TUD_WCH_USBIP_FSDEV=1 "-I{runtime.platform.path}/libraries/Adafruit_TinyUSB_Arduino/src/arduino"'
    },
    'tinyusb_usbfs': {
        'name': 'Adafruit TinyUSB with USBFS',
        'usb_flags': '-DUSBCON -DUSE_TINYUSB -DCFG_TUD_WCH_USBIP_USBFS=1 "-I{runtime.platform.path}/libraries/Adafruit_TinyUSB_Arduino/src/arduino"'
    },
    'tinyusb_usbhs': {
        'name': 'Adafruit TinyUSB with USBHS',
        'usb_flags': '-DUSBCON -DUSE_TINYUSB -DCFG_TUD_WCH_USBIP_USBHS=1 "-I{runtime.platform.path}/libraries/Adafruit_TinyUSB_Arduino/src/arduino"'
    },
}

# Series, keyed by their boards.txt id.
#   series:      folder in system/ and variants/ (build.series)
#   info:        text after the title (None: no text)
#   board_name:  name of the series in the IDE's board list
#   sections:    order of the blocks; "raw:<key>" is RAW[<key>]
#   hsi, hse:    clock menu entries in MHz; 0 is plain HSI/HSE, a list holds verbatim lines
#   pnums:       the boards (Board select). node defaults to NODE_<id without CH32>;
#                extra holds further keys after the standard ones.
board_list = {
    'CH32V00x_EVT': {
        'series': 'CH32V00x',
        'info': None,
        'board_name': 'CH32V003',
        'sections': ['pnum', 'upload', 'clock', 'opt', 'dbg', 'rtlib', 'raw:CH32V00x_EVT.serial_menu'],
        'pnums': [
            {'id': 'CH32V003F4', 'comment': ['#CH32V003F4 EVT Board'], 'label': 'CH32V003F4 TSSOP20 EVT', 'maximum_size': 16384, 'maximum_data_size': 2048, 'mcu': 'QingKe-V2A', 'chip': 'CH32V003F4', 'extra': [['build.spi_default', '-DSPI_MODULE_ENABLED']]},
            {'id': 'CH32V003A4', 'comment': [], 'label': 'CH32V003A4 SOP16', 'maximum_size': 16384, 'maximum_data_size': 2048, 'mcu': 'QingKe-V2A', 'chip': 'CH32V003A4', 'extra': [['build.spi_default', '']]},
            {'id': 'CH32V003J4', 'comment': [], 'label': 'CH32V003J4 SOP8', 'maximum_size': 16384, 'maximum_data_size': 2048, 'mcu': 'QingKe-V2A', 'chip': 'CH32V003J4', 'extra': [['build.spi_default', '']]},
        ],
        'hsi': [
            48,
            24,
            8,
            4,
            ['CH32V00x_EVT.menu.clock.15MHz_HSI=1.5MHz Internal', 'CH32V00x_EVT.menu.clock.15MHz_HSI.build.flags.clock=-DSYSCLK_FREQ_1_5MHz_HSI=1500000 -DF_CPU=1500000'],
        ],
        'hse': [48, 24, 8],
        'usb': [],
    },
    'CH32VM00X_EVT': {
        'series': 'CH32VM00X',
        'info': 'including V/M 002 004 005 006 007',
        'board_name': 'CH32V00x/M00x',
        'sections': ['pnum', 'upload', 'clock', 'opt', 'dbg', 'rtlib', 'raw:CH32VM00X_EVT.serial_menu'],
        'pnums': [
            {'id': 'CH32V002F4', 'comment': ['#CH32V002F4 TSSOP20 Board'], 'label': 'CH32V002F4 TSSOP20/QFN20', 'maximum_size': 16384, 'maximum_data_size': 4096, 'mcu': 'QingKe-V2C', 'chip': 'CH32V002F4', 'extra': [['build.ldscript', 'LinkV002.ld'], ['build.spi_default', '-DSPI_MODULE_ENABLED']]},
            {'id': 'CH32V002A4', 'comment': ['#CH32V002A4 SOP16 Board', '#CH32V002A4 cannot have SPI enabled with I2C and UART, so board default is SPI disabled'], 'label': 'CH32V002A4 SOP16', 'maximum_size': 16384, 'maximum_data_size': 4096, 'mcu': 'QingKe-V2C', 'chip': 'CH32V002A4', 'extra': [['build.ldscript', 'LinkV002.ld'], ['build.spi_default', '']]},
            {'id': 'CH32V002D4', 'comment': ['#CH32V002D4 QFN12 Board'], 'label': 'CH32V002D4 QFN12', 'maximum_size': 16384, 'maximum_data_size': 4096, 'mcu': 'QingKe-V2C', 'chip': 'CH32V002D4', 'extra': [['build.ldscript', 'LinkV002.ld'], ['build.spi_default', '']]},
            {'id': 'CH32V002J4', 'comment': ['#CH32V002J4 SOP8 Board'], 'label': 'CH32V002J4 SOP8', 'maximum_size': 16384, 'maximum_data_size': 4096, 'mcu': 'QingKe-V2C', 'chip': 'CH32V002J4', 'extra': [['build.ldscript', 'LinkV002.ld'], ['build.spi_default', '']]},
            {'id': 'CH32V006K8', 'comment': ['#CH32V006K8 QFN32 EVT Board'], 'label': 'CH32V006K8 QFN32 EVT', 'maximum_size': 63488, 'maximum_data_size': 8192, 'mcu': 'QingKe-V2C', 'chip': 'CH32V006K8', 'extra': [['build.ldscript', 'Link.ld'], ['build.spi_default', '-DSPI_MODULE_ENABLED']]},
            {'id': 'CH32V006F8', 'comment': ['#CH32V006F8 QFN20/TSSOP20 Board'], 'label': 'CH32V006F8 TSSOP20/QFN20', 'maximum_size': 63488, 'maximum_data_size': 8192, 'mcu': 'QingKe-V2C', 'chip': 'CH32V006F8', 'extra': [['build.ldscript', 'Link.ld'], ['build.spi_default', '-DSPI_MODULE_ENABLED']]},
            {'id': 'CH32V006E8', 'comment': ['#CH32V006E8 QSOP24 Board'], 'label': 'CH32V006E8 QSOP24', 'maximum_size': 63488, 'maximum_data_size': 8192, 'mcu': 'QingKe-V2C', 'chip': 'CH32V006E8', 'extra': [['build.ldscript', 'Link.ld'], ['build.spi_default', '-DSPI_MODULE_ENABLED']]},
            {'id': 'CH32M007E8', 'comment': ['#CH32M007E8 QSOP24 Board'], 'label': 'CH32M007E8 QSOP24', 'maximum_size': 63488, 'maximum_data_size': 8192, 'mcu': 'QingKe-V2C', 'chip': 'CH32M007E8', 'node': 'NODE_V007E8', 'extra': [['build.ldscript', 'Link.ld'], ['build.spi_default', '-DSPI_MODULE_ENABLED']]},
        ],
        'hsi': [
            48,
            24,
            8,
            4,
            ['#CH32VM00X_EVT.menu.clock.15MHz_HSI=1.5MHz Internal'],
            ['#CH32VM00X_EVT.menu.clock.15MHz_HSI.build.flags.clock=-DSYSCLK_FREQ_1_5MHz_HSI=1500000 -DF_CPU=1500000'],
        ],
        'hse': [48, 24, 8],
        'usb': [],
    },
    'CH32X035_EVT': {
        'series': 'CH32X035',
        'info': '',
        'board_name': 'CH32X035/X033',
        'sections': ['pnum', 'upload', 'clock', 'opt', 'dbg', 'rtlib', 'raw:CH32X035_EVT.serial_menu', 'raw:CH32X035_EVT.usb_menu'],
        'pnums': [
            {'id': 'CH32X035G8U', 'comment': ['#CH32X035G8U EVT Board'], 'label': 'CH32X035G8U QFN28 EVT', 'maximum_size': 63488, 'maximum_data_size': 20480, 'mcu': 'QingKe-V4C', 'chip': 'CH32X035G8U'},
            {'id': 'CH32X033F8P', 'comment': ['#CH32X033F8P EVT Board'], 'label': 'CH32X033F8P TSSOP20', 'maximum_size': 63488, 'maximum_data_size': 20480, 'mcu': 'QingKe-V4C', 'chip': 'CH32X033F8P'},
        ],
        'hsi': [48, 24, 16, 12, 8],
        'hse': [],
        'usb': [],
    },
    'CH32V10x_EVT': {
        'series': 'CH32V10x',
        'info': '-lprintf, CH32V10x_3V3: 3.3V power supply  CH32V10x_5V: 5V power supply',
        'board_name': 'CH32V10x',
        'sections': ['pnum', 'upload', 'clock', 'opt', 'dbg', 'rtlib', 'raw:CH32V10x_EVT.serial_menu'],
        'pnums': [
            {'id': 'CH32V103R8T6', 'comment': ['#CH32V103R8T6 EVT Board'], 'label': 'CH32V103R8T6 EVT', 'maximum_size': 65536, 'maximum_data_size': 20480, 'mcu': 'QingKe-V3A', 'chip': 'CH32V10x_3V3'},
        ],
        'hsi': [72, 56, 48, 8],
        'hse': [72, 56, 48, 8],
        'usb': [],
    },
    'CH32V20x_EVT': {
        'series': 'CH32V20x',
        'info': '',
        'board_name': 'CH32V20x',
        'sections': ['pnum', 'raw:CH32V20x_EVT.serial_menu', 'usb', 'upload', 'clock', 'opt', 'dbg', 'rtlib'],
        'pnums': [
            {'id': 'CH32V203RB', 'comment': ['#CH32V203RB LQFP64 (CH32V203R-EVT-R1 CH32V203C8T6)'], 'label': 'CH32V203RB LQFP64 EVT', 'maximum_size': 131072, 'maximum_data_size': 65536, 'mcu': 'QingKe-V4C', 'chip': 'CH32V203'},
            {'id': 'CH32V203G8', 'comment': ['#CH32V203G8 QSOP28'], 'label': 'CH32V203G8 QSOP28', 'maximum_size': 65536, 'maximum_data_size': 20480, 'mcu': 'QingKe-V4B', 'chip': 'CH32V203'},
            {'id': 'CH32V203G6', 'comment': ['#CH32V203G6 QFN28'], 'label': 'CH32V203G6 QFN28', 'maximum_size': 32768, 'maximum_data_size': 10240, 'mcu': 'QingKe-V4B', 'chip': 'CH32V203'},
            {'id': 'CH32V203C8', 'comment': ['#CH32V203C8 LQFP/QFN48 EVT Board (CH32V203C8T6-EVT-R0 LQFP48)', '# TODO: Not supported yet: the only known other V203 EVT Board CH32V203F6P6-EVT-R0 TSSOP20.'], 'label': 'CH32V203C8 LQFP/QFN48 EVT', 'maximum_size': 65536, 'maximum_data_size': 20480, 'mcu': 'QingKe-V4B', 'chip': 'CH32V203'},
            {'id': 'CH32V203C6', 'comment': ['#CH32V203C6 LQFP48'], 'label': 'CH32V203C6 LQFP48', 'maximum_size': 32768, 'maximum_data_size': 10240, 'mcu': 'QingKe-V4B', 'chip': 'CH32V203'},
            {'id': 'CH32V203G6_ADAFRUIT_QTPY', 'comment': ['#Adafruit QTPy CH32V203G6 Board'], 'label': 'Adafruit QTPy CH32V203G6', 'maximum_size': 229376, 'maximum_data_size': 10240, 'mcu': 'QingKe-V4B', 'chip': 'CH32V203'},
            {'id': 'CH32V203G6_LANA_TNY', 'comment': ['#LANA TNY CH32V203G6 Board'], 'label': 'LANA TNY CH32V203G6', 'maximum_size': 229376, 'maximum_data_size': 10240, 'mcu': 'QingKe-V4B', 'chip': 'CH32V203'},
        ],
        'usb': ['tinyusb_usbd', 'tinyusb_usbfs'],
        'hsi': [144, 120, 96, 72, 56, 48, 0],
        'hse': [144, 120, 96, 72, 56, 48, 0],
    },
    'CH32V30x_EVT': {
        'series': 'CH32V30x',
        'info': '-lprintfloat, CH32V30x_C: connected product_line  CH32V30x: normal product_line',
        'board_name': 'CH32V30x',
        'sections': ['pnum', 'raw:CH32V30x_EVT.serial_menu', 'usb', 'upload', 'clock', 'opt', 'dbg', 'rtlib'],
        'pnums': [
            {'id': 'CH32V307VCT6', 'comment': ['#CH32V307VCT6 EVT Board'], 'label': 'CH32V307VCT6 EVT', 'maximum_size': 262144, 'maximum_data_size': 65536, 'mcu': 'QingKe-V4F', 'chip': 'CH32V30x_C'},
        ],
        'usb': ['tinyusb_usbhs', 'tinyusb_usbfs'],
        'hsi': [144, 120, 96, 72, 56, 48, 0],
        'hse': [144, 120, 96, 72, 56, 48, 0],
    },
    'CH32L10x_EVT': {
        'series': 'CH32L10x',
        'info': '-lprintf',
        'board_name': 'CH32L10x',
        'sections': ['pnum', 'upload', 'clock', 'opt', 'dbg', 'rtlib', 'raw:CH32L10x_EVT.serial_menu'],
        'pnums': [
            {'id': 'CH32L103C8T6', 'comment': ['#CH32L103C8T6 EVT Board'], 'label': 'CH32L103C8T6 EVT', 'maximum_size': 65536, 'maximum_data_size': 20480, 'mcu': 'QingKe-V4C', 'chip': 'CH32L10x'},
        ],
        'hsi': [96, 72, 56, 48, 0, 'HSI_LP'],
        'hse': [96, 72, 56, 48, 0],
        'usb': [],
    },
}

# Blocks written by hand, copied verbatim
RAW = {
    'header': """\
# See: https://arduino.github.io/arduino-cli/latest/platform-specification/

# Note: menu position is alphabetical by key. xserial is before Yperi
menu.pnum=Board select
menu.clock=Clock select
menu.usb=USB support (if available)
menu.xusb=USB speed (if available)
menu.xserial=U(S)ART select
menu.virtio=Virtual serial support

menu.opt=Optimize
menu.dbg=Debug symbols and core logs
menu.rtlib=C Runtime Library
menu.upload_method=Upload method

#menu.Yperi=Peripherals
menu.YperiADC=ADC Module
menu.YperiUART=UART Module
menu.YperiSPI=SPI Module
menu.YperiI2C=I2C Module
menu.YperiTimer=Hardware Timer""",
    'CH32V00x_EVT.serial_menu': """\
# Serial port and pinmap selection
# Using SERIAL_UART_INSTANCE=0 means board default; SERIAL_UART_INSTANCE=1 means Serial1.
# Using SERIAL_UART_PINMAP=2 means use second pinmap, eg. PIN_RX1_2.
# The Board default pinmap is used when SERIAL_UART_PINMAP=0 or undefined.
# Negative value -1 means no pinmap and don't use the board default pinmap. 
CH32V00x_EVT.menu.xserial.boardDefault=Serial=Board Default
CH32V00x_EVT.menu.xserial.boardDefault.build.serial_flags=-DSERIAL_UART_INSTANCE=0
CH32V00x_EVT.menu.xserial.serial1=Serial=Serial1 (TX/RX=PD5/PD6)
CH32V00x_EVT.menu.xserial.serial1.build.serial_flags=-DSERIAL_UART_INSTANCE=1 -DSERIAL_UART_PINMAP=-1
CH32V00x_EVT.menu.xserial.serial1_2=Serial=Serial1_2 (TX/RX=PD6/PD5)
CH32V00x_EVT.menu.xserial.serial1_2.build.serial_flags=-DSERIAL_UART_INSTANCE=1 -DSERIAL_UART_PINMAP=2
CH32V00x_EVT.menu.xserial.serial1_3=Serial=Serial1_3 (TX/RX=PC0/PC1)
CH32V00x_EVT.menu.xserial.serial1_3.build.serial_flags=-DSERIAL_UART_INSTANCE=1 -DSERIAL_UART_PINMAP=3
CH32V00x_EVT.menu.xserial.none=No Serial (smallest sketch)
CH32V00x_EVT.menu.xserial.none.build.serial_flags=-DHWSERIAL_NONE

# Other peripheral selection. -DIDE_MENU_PERIPHERALS disables any definitions made in the variant header.
CH32V00x_EVT.build.periIDE=-DIDE_MENU_PERIPHERALS

# Peripherals Options
CH32V00x_EVT.menu.YperiADC.enable=enabled (default)
CH32V00x_EVT.menu.YperiADC.enable.build.periADC=-DADC_MODULE_ENABLED
CH32V00x_EVT.menu.YperiADC.disable=disabled
CH32V00x_EVT.menu.YperiADC.disable.build.periADC=

CH32V00x_EVT.menu.YperiUART.enable=enabled (default)
CH32V00x_EVT.menu.YperiUART.enable.build.periUART=-DUART_MODULE_ENABLED
CH32V00x_EVT.menu.YperiUART.disable=disabled
CH32V00x_EVT.menu.YperiUART.disable.build.periUART=

CH32V00x_EVT.menu.YperiSPI.auto=Board default
# (F4 enabled; A4/J4 disabled)
CH32V00x_EVT.menu.YperiSPI.auto.build.periSPI={build.spi_default}
CH32V00x_EVT.menu.YperiSPI.enable=enabled (F4 only)
CH32V00x_EVT.menu.YperiSPI.enable.build.periSPI=-DSPI_MODULE_ENABLED
CH32V00x_EVT.menu.YperiSPI.disable=disabled
CH32V00x_EVT.menu.YperiSPI.disable.build.periSPI=

CH32V00x_EVT.menu.YperiI2C.enable=enabled (default)
CH32V00x_EVT.menu.YperiI2C.enable.build.periI2C=-DI2C_MODULE_ENABLED -DOPT_I2C_SLAVE=1
CH32V00x_EVT.menu.YperiI2C.disableslave=I2C slave disabled
CH32V00x_EVT.menu.YperiI2C.disableslave.build.periI2C=-DI2C_MODULE_ENABLED -DOPT_I2C_SLAVE=0
CH32V00x_EVT.menu.YperiI2C.disable=I2C disabled
CH32V00x_EVT.menu.YperiI2C.disable.build.periI2C=

CH32V00x_EVT.menu.YperiTimer.enable=enabled (default)
CH32V00x_EVT.menu.YperiTimer.enable.build.periTimer=-DTIM_MODULE_ENABLED
CH32V00x_EVT.menu.YperiTimer.disable=disabled
CH32V00x_EVT.menu.YperiTimer.disable.build.periTimer=""",
    'CH32VM00X_EVT.serial_menu': """\
# Serial port and pinmap selection
# VM00X USART1 pinmaps TX/RX: 0=PD5/PD6 _1=PD6/PD5 _2=PD0/PD1 _3=PC0/PC1 _4=PD1/PB3 _5=PB3/PD1 _6=PC5/PC6, _7=PB5/PB6, _8=PA0/PA1 _9=PA0/PC4
# V002/V004: no port B => 0/1/2/3/8/9
# Using SERIAL_UART_INSTANCE=0 means board default; SERIAL_UART_INSTANCE=1 means Serial1.
# Using SERIAL_UART_PINMAP=2 means use second pinmap, eg. PIN_RX1_2.
# The Board default pinmap is used when SERIAL_UART_PINMAP=0 or undefined.
# Negative value -1 means no pinmap and don't use the board default pinmap. 
CH32VM00X_EVT.menu.xserial.boardDefault=Serial=Board Default
CH32VM00X_EVT.menu.xserial.boardDefault.build.serial_flags=-DSERIAL_UART_INSTANCE=0
CH32VM00X_EVT.menu.xserial.serial1=Serial=Serial1 (TX/RX=PD5/PD6)
CH32VM00X_EVT.menu.xserial.serial1.build.serial_flags=-DSERIAL_UART_INSTANCE=1 -DSERIAL_UART_PINMAP=-1
CH32VM00X_EVT.menu.xserial.serial1_2=Serial=Serial1_1 (TX/RX=PD6/PD5)
CH32VM00X_EVT.menu.xserial.serial1_2.build.serial_flags=-DSERIAL_UART_INSTANCE=1 -DSERIAL_UART_PINMAP=1
CH32VM00X_EVT.menu.xserial.serial1_3=Serial=Serial1_3 (TX/RX=PC0/PC1)
CH32VM00X_EVT.menu.xserial.serial1_3.build.serial_flags=-DSERIAL_UART_INSTANCE=1 -DSERIAL_UART_PINMAP=3
CH32VM00X_EVT.menu.xserial.serial2=Serial=Serial2 (V005/6/7)
CH32VM00X_EVT.menu.xserial.serial2.build.serial_flags=-DSERIAL_UART_INSTANCE=2 -DSERIAL_UART_PINMAP=-1
CH32VM00X_EVT.menu.xserial.serialMulti=Dual Serial1-Serial2 (V005/6/7)
CH32VM00X_EVT.menu.xserial.serialMulti.build.serial_flags=-DSERIAL_UART_ENABLE_ALL=1 -DSERIAL_UART_PINMAP=-1
CH32VM00X_EVT.menu.xserial.none=No Serial (smallest sketch)
CH32VM00X_EVT.menu.xserial.none.build.serial_flags=-DHWSERIAL_NONE

# Other peripheral selection. -DIDE_MENU_PERIPHERALS disables any definitions made in the variant header.
CH32VM00X_EVT.build.periIDE=-DIDE_MENU_PERIPHERALS

# Peripherals Options
CH32VM00X_EVT.menu.YperiADC.enable=enabled (default)
CH32VM00X_EVT.menu.YperiADC.enable.build.periADC=-DADC_MODULE_ENABLED
CH32VM00X_EVT.menu.YperiADC.disable=disabled
CH32VM00X_EVT.menu.YperiADC.disable.build.periADC=

CH32VM00X_EVT.menu.YperiUART.enable=enabled (default)
CH32VM00X_EVT.menu.YperiUART.enable.build.periUART=-DUART_MODULE_ENABLED
CH32VM00X_EVT.menu.YperiUART.disable=disabled
CH32VM00X_EVT.menu.YperiUART.disable.build.periUART=

CH32VM00X_EVT.menu.YperiSPI.auto=Board default
# (F4/A4 enabled; D4/J4 disabled)
CH32VM00X_EVT.menu.YperiSPI.auto.build.periSPI={build.spi_default}
CH32VM00X_EVT.menu.YperiSPI.enable=enabled (F4/A4 only)
CH32VM00X_EVT.menu.YperiSPI.enable.build.periSPI=-DSPI_MODULE_ENABLED
CH32VM00X_EVT.menu.YperiSPI.disable=disabled
CH32VM00X_EVT.menu.YperiSPI.disable.build.periSPI=

CH32VM00X_EVT.menu.YperiI2C.enable=enabled (default)
CH32VM00X_EVT.menu.YperiI2C.enable.build.periI2C=-DI2C_MODULE_ENABLED -DOPT_I2C_SLAVE=1
CH32VM00X_EVT.menu.YperiI2C.disableslave=I2C slave disabled
CH32VM00X_EVT.menu.YperiI2C.disableslave.build.periI2C=-DI2C_MODULE_ENABLED -DOPT_I2C_SLAVE=0
CH32VM00X_EVT.menu.YperiI2C.disable=I2C disabled
CH32VM00X_EVT.menu.YperiI2C.disable.build.periI2C=

CH32VM00X_EVT.menu.YperiTimer.enable=enabled (default)
CH32VM00X_EVT.menu.YperiTimer.enable.build.periTimer=-DTIM_MODULE_ENABLED
CH32VM00X_EVT.menu.YperiTimer.disable=disabled
CH32VM00X_EVT.menu.YperiTimer.disable.build.periTimer=""",
    'CH32X035_EVT.serial_menu': """\
# Serial port selection
CH32X035_EVT.menu.xserial.boardDefault=Serial=Board Default
CH32X035_EVT.menu.xserial.boardDefault.build.serial_flags=-DSERIAL_UART_INSTANCE=0
CH32X035_EVT.menu.xserial.serial1=Serial=Serial1
CH32X035_EVT.menu.xserial.serial1.build.serial_flags=-DSERIAL_UART_INSTANCE=1
CH32X035_EVT.menu.xserial.serial2=Serial=Serial2
CH32X035_EVT.menu.xserial.serial2.build.serial_flags=-DSERIAL_UART_INSTANCE=2
CH32X035_EVT.menu.xserial.serial3=Serial=Serial3 (X035 only)
CH32X035_EVT.menu.xserial.serial3.build.serial_flags=-DSERIAL_UART_INSTANCE=3
CH32X035_EVT.menu.xserial.serial4=Serial=Serial4
CH32X035_EVT.menu.xserial.serial4.build.serial_flags=-DSERIAL_UART_INSTANCE=4
CH32X035_EVT.menu.xserial.serialMulti=Multiple (Serial1-Serial4)
CH32X035_EVT.menu.xserial.serialMulti.build.serial_flags=-DSERIAL_UART_ENABLE_ALL=1
CH32X035_EVT.menu.xserial.none=No Serial (smallest sketch)
CH32X035_EVT.menu.xserial.none.build.serial_flags=-DHWSERIAL_NONE""",
    'CH32X035_EVT.usb_menu': '''\
# USB support
CH32X035_EVT.menu.usb.none=None
CH32X035_EVT.menu.usb.none.build.usb_flags=
CH32X035_EVT.menu.usb.usbcdc=USB CDC Serial for CH32X033/35 (TODO)
CH32X035_EVT.menu.usb.usbcdc.build.usb_flags=-DUSBCON -DUSE_TINYUSB -DCFG_TUD_WCH_USBIP_FSDEV=1 "-I{runtime.platform.path}/libraries/Adafruit_TinyUSB_Arduino/src/arduino"''',
    'CH32V10x_EVT.serial_menu': """\
# Serial port selection
CH32V10x_EVT.menu.xserial.boardDefault=Serial=Board Defaul
CH32V10x_EVT.menu.xserial.boardDefault.build.serial_flags=-DSERIAL_UART_INSTANCE=0
CH32V10x_EVT.menu.xserial.serial1=Serial=Serial1
CH32V10x_EVT.menu.xserial.serial1.build.serial_flags=-DSERIAL_UART_INSTANCE=1
CH32V10x_EVT.menu.xserial.serial2=Serial=Serial2
CH32V10x_EVT.menu.xserial.serial2.build.serial_flags=-DSERIAL_UART_INSTANCE=2
CH32V10x_EVT.menu.xserial.serial3=Serial=Serial3
CH32V10x_EVT.menu.xserial.serial3.build.serial_flags=-DSERIAL_UART_INSTANCE=3
CH32V10x_EVT.menu.xserial.serialMulti=Multiple (Serial1-Serial3)
CH32V10x_EVT.menu.xserial.serialMulti.build.serial_flags=-DSERIAL_UART_ENABLE_ALL=1
CH32V10x_EVT.menu.xserial.none=No Serial (smallest sketch)
CH32V10x_EVT.menu.xserial.none.build.serial_flags=-DHWSERIAL_NONE""",
    'CH32V20x_EVT.serial_menu': """\
# Serial port selection
CH32V20x_EVT.menu.xserial.boardDefault=Serial=Board Default
CH32V20x_EVT.menu.xserial.boardDefault.build.serial_flags=-DSERIAL_UART_INSTANCE=0
CH32V20x_EVT.menu.xserial.serial1=Serial=Serial1 (not on F6)
CH32V20x_EVT.menu.xserial.serial1.build.serial_flags=-DSERIAL_UART_INSTANCE=1
CH32V20x_EVT.menu.xserial.serial2=Serial=Serial2
CH32V20x_EVT.menu.xserial.serial2.build.serial_flags=-DSERIAL_UART_INSTANCE=2
CH32V20x_EVT.menu.xserial.serial3=Serial=Serial3 (only C8/RB)
CH32V20x_EVT.menu.xserial.serial3.build.serial_flags=-DSERIAL_UART_INSTANCE=3
CH32V20x_EVT.menu.xserial.serial4=Serial=Serial4 (only C8/RB)
CH32V20x_EVT.menu.xserial.serial4.build.serial_flags=-DSERIAL_UART_INSTANCE=4
CH32V20x_EVT.menu.xserial.serialMulti=Multiple (Serial1-Serial4)
CH32V20x_EVT.menu.xserial.serialMulti.build.serial_flags=-DSERIAL_UART_ENABLE_ALL=1
CH32V20x_EVT.menu.xserial.none=No Serial (smallest sketch)
CH32V20x_EVT.menu.xserial.none.build.serial_flags=-DHWSERIAL_NONE""",
    'CH32V30x_EVT.serial_menu': """\
# Serial port selection
CH32V30x_EVT.menu.xserial.boardDefault=Serial=Board Default
CH32V30x_EVT.menu.xserial.boardDefault.build.serial_flags=-DSERIAL_UART_INSTANCE=0
CH32V30x_EVT.menu.xserial.serial1=Serial=Serial1
CH32V30x_EVT.menu.xserial.serial1.build.serial_flags=-DSERIAL_UART_INSTANCE=1
CH32V30x_EVT.menu.xserial.serial2=Serial=Serial2
CH32V30x_EVT.menu.xserial.serial2.build.serial_flags=-DSERIAL_UART_INSTANCE=2
CH32V30x_EVT.menu.xserial.serial3=Serial=Serial3
CH32V30x_EVT.menu.xserial.serial3.build.serial_flags=-DSERIAL_UART_INSTANCE=3
CH32V30x_EVT.menu.xserial.serial4=Serial=Serial4
CH32V30x_EVT.menu.xserial.serial4.build.serial_flags=-DSERIAL_UART_INSTANCE=4
CH32V30x_EVT.menu.xserial.serial5=Serial=Serial5
CH32V30x_EVT.menu.xserial.serial5.build.serial_flags=-DSERIAL_UART_INSTANCE=5
CH32V30x_EVT.menu.xserial.serial6=Serial=Serial6 (V303/V307)
CH32V30x_EVT.menu.xserial.serial6.build.serial_flags=-DSERIAL_UART_INSTANCE=6
CH32V30x_EVT.menu.xserial.serial7=Serial=Serial7 (V303/V307)
CH32V30x_EVT.menu.xserial.serial7.build.serial_flags=-DSERIAL_UART_INSTANCE=7
CH32V30x_EVT.menu.xserial.serial8=Serial=Serial8 (V303/V307)
CH32V30x_EVT.menu.xserial.serial8.build.serial_flags=-DSERIAL_UART_INSTANCE=8
CH32V30x_EVT.menu.xserial.serialMulti=Multiple (Serial1-Serial8)
CH32V30x_EVT.menu.xserial.serialMulti.build.serial_flags=-DSERIAL_UART_ENABLE_ALL=1
CH32V30x_EVT.menu.xserial.none=No Serial (smallest sketch)
CH32V30x_EVT.menu.xserial.none.build.serial_flags=-DHWSERIAL_NONE""",
    'CH32L10x_EVT.serial_menu': """\
# Serial port selection
CH32L10x_EVT.menu.xserial.boardDefault=Serial=Board Default
CH32L10x_EVT.menu.xserial.boardDefault.build.serial_flags=-DSERIAL_UART_INSTANCE=0
CH32L10x_EVT.menu.xserial.serial1=Serial=Serial1
CH32L10x_EVT.menu.xserial.serial1.build.serial_flags=-DSERIAL_UART_INSTANCE=1
CH32L10x_EVT.menu.xserial.serial2=Serial=Serial2
CH32L10x_EVT.menu.xserial.serial2.build.serial_flags=-DSERIAL_UART_INSTANCE=2
CH32L10x_EVT.menu.xserial.serial3=Serial=Serial3
CH32L10x_EVT.menu.xserial.serial3.build.serial_flags=-DSERIAL_UART_INSTANCE=3
CH32L10x_EVT.menu.xserial.serial4=Serial=Serial4
CH32L10x_EVT.menu.xserial.serial4.build.serial_flags=-DSERIAL_UART_INSTANCE=4
CH32L10x_EVT.menu.xserial.serialMulti=Multiple (Serial1-Serial4)
CH32L10x_EVT.menu.xserial.serialMulti.build.serial_flags=-DSERIAL_UART_ENABLE_ALL=1
CH32L10x_EVT.menu.xserial.none=No Serial (smallest sketch)
CH32L10x_EVT.menu.xserial.none.build.serial_flags=-DHWSERIAL_NONE""",
    'CH32V4x7_BOARDS': """\
##############################################################################
##CH32V4x7 Board series

CH32V4x7_BOARDS.name=CH32V4x7
CH32V4x7_BOARDS.build.board=CH32V4x7_BOARDS
CH32V4x7_BOARDS.debug.tool=

# Shared Metro configuration: preserve the installed 32 KiB TinyUF2 bootloader.
CH32V4x7_BOARDS.build.core=arduino
CH32V4x7_BOARDS.build.series=CH32V4x7
CH32V4x7_BOARDS.build.variant=CH32V4x7/ADAFRUIT_METRO
CH32V4x7_BOARDS.build.variant_h=variant_ADAFRUIT_METRO.h
CH32V4x7_BOARDS.build.mcu=QingKe-V3V
CH32V4x7_BOARDS.build.march=rv32imac
CH32V4x7_BOARDS.build.mabi=ilp32
CH32V4x7_BOARDS.build.f_cpu=100000000
CH32V4x7_BOARDS.build.flags.clock=-DF_CPU=100000000 -DHSE_VALUE=25000000
CH32V4x7_BOARDS.build.flags.optimize=-Os
CH32V4x7_BOARDS.build.flags.debug=-DNDEBUG
CH32V4x7_BOARDS.build.flags.ldflags=--specs=nano.specs --specs=nosys.specs -Wl,--defsym=__FLASH_ORIGIN=0x8000
CH32V4x7_BOARDS.build.math_lib_gcc=-lm
CH32V4x7_BOARDS.build.ch_extra_lib=
CH32V4x7_BOARDS.build.IQ_math_RV32=
CH32V4x7_BOARDS.build.serial_flags=-DSERIAL_UART_INSTANCE=1
CH32V4x7_BOARDS.build.extra_flags=-DWIRE_I3C -DOPT_I2C_SLAVE=1
CH32V4x7_BOARDS.build.vid=0x239A
CH32V4x7_BOARDS.build.usb_flags=-DUSBCON -DUSE_TINYUSB -DUSB_VID={build.vid} -DUSB_PID={build.pid} "-I{runtime.platform.path}/libraries/Adafruit_TinyUSB_Arduino/src/arduino"
CH32V4x7_BOARDS.build.flash_offset=0x8000
CH32V4x7_BOARDS.build.uf2_family=0x7b8c32a7
CH32V4x7_BOARDS.build.preferred_out_format=uf2
CH32V4x7_BOARDS.upload.maximum_size=491520
CH32V4x7_BOARDS.upload.maximum_data_size=203776

# USB discovery identifies the family; choose the fitted chip in Board select.
CH32V4x7_BOARDS.vid.0=0x239A
CH32V4x7_BOARDS.pid.0=0x817D
CH32V4x7_BOARDS.vid.1=0x239A
CH32V4x7_BOARDS.pid.1=0x817F

# Clock Select
CH32V4x7_BOARDS.menu.clock.100MHz=100 MHz (hardware I2C)
CH32V4x7_BOARDS.menu.clock.100MHz.build.f_cpu=100000000
CH32V4x7_BOARDS.menu.clock.100MHz.build.flags.clock=-DF_CPU=100000000 -DHSE_VALUE=25000000
CH32V4x7_BOARDS.menu.clock.200MHz=200 MHz (I3C Wire unavailable)
CH32V4x7_BOARDS.menu.clock.200MHz.build.f_cpu=200000000
CH32V4x7_BOARDS.menu.clock.200MHz.build.flags.clock=-DF_CPU=200000000 -DHSE_VALUE=25000000

# Upload menu
CH32V4x7_BOARDS.menu.upload_method.uf2=TinyUF2 (USB drive)
CH32V4x7_BOARDS.menu.upload_method.uf2.upload.tool=uf2
CH32V4x7_BOARDS.menu.upload_method.uf2.upload.tool.default=uf2
CH32V4x7_BOARDS.menu.upload_method.uf2.upload.protocol=
CH32V4x7_BOARDS.menu.upload_method.uf2.recipe.objcopy.uf2.pattern={tools.uf2.convert.pattern}

# Adafruit Metro CH32V407
CH32V4x7_BOARDS.menu.pnum.ADAFRUIT_METRO_CH32V407=Adafruit Metro CH32V407
CH32V4x7_BOARDS.menu.pnum.ADAFRUIT_METRO_CH32V407.build.board=ADAFRUIT_METRO_CH32V407
CH32V4x7_BOARDS.menu.pnum.ADAFRUIT_METRO_CH32V407.build.chip=CH32V407
CH32V4x7_BOARDS.menu.pnum.ADAFRUIT_METRO_CH32V407.build.pid=0x817D

# Adafruit Metro CH32V467
CH32V4x7_BOARDS.menu.pnum.ADAFRUIT_METRO_CH32V467=Adafruit Metro CH32V467
CH32V4x7_BOARDS.menu.pnum.ADAFRUIT_METRO_CH32V467.build.board=ADAFRUIT_METRO_CH32V467
CH32V4x7_BOARDS.menu.pnum.ADAFRUIT_METRO_CH32V467.build.chip=CH32V467
CH32V4x7_BOARDS.menu.pnum.ADAFRUIT_METRO_CH32V467.build.pid=0x817F""",
}

# Order of the series and of the verbatim series (CH32V4x7_BOARDS) in boards.txt
ORDER = ['CH32V00x_EVT', 'CH32VM00X_EVT', 'CH32X035_EVT', 'CH32V10x_EVT', 'CH32V20x_EVT', 'CH32V30x_EVT', 'CH32L10x_EVT', 'CH32V4x7_BOARDS']

# Blocks are separated by two empty lines; the exceptions, by block
# (series id, "<series id>.<section>" or RAW key)
GAPS = {'CH32V00x_EVT': 3, 'CH32V00x_EVT.clock': 3, 'CH32X035_EVT': 3, 'CH32V10x_EVT': 4, 'CH32V20x_EVT': 4, 'CH32V30x_EVT': 4, 'CH32L10x_EVT': 4, 'CH32V4x7_BOARDS': 1}


def header(name, s):
    return ['#' * 78,
            f'##{name} Board' + ('' if s['info'] is None else '   ' + s['info']),
            '',
            f'{name}.name={s["board_name"]}',
            f'{name}.build.core=arduino',
            f'{name}.build.board={name}',
            f'{name}.upload.maximum_size=0',
            f'{name}.upload.maximum_data_size=0',
            f'{name}.build.variant_h=variant_{{build.board}}.h',
            f'{name}.debug.tool=gdb-WCH_LinkE']


def pnum(name, s):
    blocks = []
    for p in s['pnums']:
        pid, mcu = p['id'], mcu_list[p['mcu']]
        menu = f'{name}.menu.pnum.{pid}'
        lines = list(p['comment']) + [
            f'{menu}={p["label"]}',
            f'{menu}.node={p.get("node", pid.replace("CH32", "NODE_"))}',
            f'{menu}.upload.maximum_size={p["maximum_size"]}',
            f'{menu}.upload.maximum_data_size={p["maximum_data_size"]}',
            f'{menu}.build.mcu={p["mcu"]}',
            f'{menu}.build.board={pid}',
            f'{menu}.build.series={s["series"]}',
            f'{menu}.build.variant={s["series"]}/{pid}',
            f'{menu}.build.chip={p["chip"]}',
            f'{menu}.build.march={mcu["march"]}',
            f'{menu}.build.mabi={mcu["mabi"]}',
            f'{menu}.build.math_lib_gcc=-lm',
            f'{menu}.build.IQ_math_RV32=',
            f'{menu}.build.ch_extra_lib={mcu["ch_extra_lib"]}',
        ] + [f'{menu}.{k}={v}' for k, v in p.get('extra', [])]
        blocks.append('\n'.join(lines))
    return ['\n\n'.join(blocks)]


def usb(name, s):
    menu = f'{name}.menu.usb'
    lines = ['# USB support', f'{menu}.none=None', f'{menu}.none.build.usb_flags=']
    for u in s['usb']:
        lines += [f'{menu}.{u}={usb_list[u]["name"]}',
                  f'{menu}.{u}.build.usb_flags={usb_list[u]["usb_flags"]}']
    return lines


def upload(name, s):
    menu = f'{name}.menu.upload_method'
    return ['# Upload menu',
            f'{menu}.swdMethod=WCH-SWD',
            f'{menu}.swdMethod.upload.protocol=',
            f'{menu}.swdMethod.upload.options=',
            f'{menu}.swdMethod.upload.tool=WCH_linkE',
            f'{menu}.ispMethod=WCH-ISP',
            f'{menu}.ispMethod.upload.protocol=',
            f'{menu}.ispMethod.upload.options=',
            f'{menu}.ispMethod.upload.tool=wchisp']


def clock(name, s):
    menu = f'{name}.menu.clock'
    lines = ['# Clock Select']
    for src, label in (('HSI', 'Internal'), ('HSE', 'External')):
        for f in s[src.lower()]:
            if isinstance(f, list):
                lines += f
            elif f == 0:
                lines += [f'{menu}.{src}={src} {label}',
                          f'{menu}.{src}.build.flags.clock=-DSYSCLK_FREQ_{src}={src}_VALUE -DF_CPU={src}_VALUE']
            elif f == 'HSI_LP':
                lines += [f'{menu}.HSI_LP=HSI_LP {label}',
                          f'{menu}.HSI_LP.build.flags.clock=-DSYSCLK_FREQ_HSI_LP=HSI_LP_VALUE -DF_CPU=HSI_LP_VALUE']
            else:
                lines += [f'{menu}.{f}MHz_{src}={f}MHz {label}',
                          f'{menu}.{f}MHz_{src}.build.flags.clock=-DSYSCLK_FREQ_{f}MHz_{src}={f}000000 -DF_CPU={f}000000']
    return lines


def opt(name, s):
    menu = f'{name}.menu.opt'
    lines = ['# Optimizations']
    for key, label, flags in (('os', 'Smallest (-Os default)', '-Os'), ('o1', 'Fast (-O1)', '-O1'),
                              ('o2', 'Faster (-O2)', '-O2'), ('o3', 'Fastest (-O3)', '-O3')):
        lto_label = label.replace(' default)', ')') + ' with LTO'
        lines += [f'{menu}.{key}std={label}', f'{menu}.{key}std.build.flags.optimize={flags}',
                  f'{menu}.{key}lto={lto_label}', f'{menu}.{key}lto.build.flags.optimize={flags} -flto']
    lines += [f'{menu}.ogstd=Debug (-Og)', f'{menu}.ogstd.build.flags.optimize=-Og',
              f'{menu}.o0std=No Optimization (-O0)', f'{menu}.o0std.build.flags.optimize=-O0']
    return lines


def dbg(name, s):
    menu = f'{name}.menu.dbg'
    return ['# Debug information',
            f'{menu}.none=None',
            f'{menu}.none.build.flags.debug=-DNDEBUG',
            f'{menu}.enable_sym=Symbols Enabled (-g)',
            f'{menu}.enable_sym.build.flags.debug=-g -DNDEBUG',
            f'{menu}.enable_log=Core logs Enabled',
            f'{menu}.enable_log.build.flags.debug=',
            f'{menu}.enable_all=Core Logs and Symbols Enabled (-g)',
            f'{menu}.enable_all.build.flags.debug=-g']


def rtlib(name, s):
    menu = f'{name}.menu.rtlib'
    specs = '--specs=nano.specs --specs=nosys.specs'
    return ['# C Runtime Library',
            f'{menu}.nano=Newlib Nano (default)',
            f'{menu}.nano.build.flags.ldflags={specs}',
            f'{menu}.nanofp=Newlib Nano + Float Printf',
            f'{menu}.nanofp.build.flags.ldflags={specs} -u _printf_float',
            f'{menu}.nanofs=Newlib Nano + Float Scanf',
            f'{menu}.nanofs.build.flags.ldflags={specs} -u _scanf_float',
            f'{menu}.nanofps=Newlib Nano + Float Printf/Scanf',
            f'{menu}.nanofps.build.flags.ldflags={specs} -u _printf_float -u _scanf_float',
            f'{menu}.full=Newlib Standard',
            f'{menu}.full.build.flags.ldflags=--specs=nosys.specs']


SECTIONS = {'pnum': pnum, 'usb': usb, 'upload': upload, 'clock': clock,
            'opt': opt, 'dbg': dbg, 'rtlib': rtlib}


def make_boards_txt():
    out = [RAW['header']]

    def add(key, block):
        out.append('\n' * (GAPS.get(key, 2) + 1) + block)

    for key in ORDER:
        if key in RAW:
            add(key, RAW[key])
            continue
        s = board_list[key]
        add(key, '\n'.join(header(key, s)))
        for sec in s['sections']:
            if sec.startswith('raw:'):
                add(sec[4:], RAW[sec[4:]])
            else:
                add(f'{key}.{sec}', '\n'.join(SECTIONS[sec](key, s)))
    return ''.join(out) + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--check', action='store_true',
                        help='exit 1 if boards.txt differs from the generated file')
    args = parser.parse_args()
    text = make_boards_txt()
    if args.check:
        current = BOARDS_TXT.read_text(encoding='utf-8').replace('\r\n', '\n')
        if current != text:
            sys.stdout.writelines(difflib.unified_diff(
                current.splitlines(True), text.splitlines(True), 'boards.txt', 'generated'))
            sys.exit(1)
        print('boards.txt is up to date')
        return
    BOARDS_TXT.write_text(text, encoding='utf-8', newline='\n')
    print(f'wrote {BOARDS_TXT}')


if __name__ == '__main__':
    main()
