#!/usr/bin/env python3
"""Generate boards.txt.

    python tools/makeboards.py           write boards.txt
    python tools/makeboards.py --check   exit 1 if boards.txt is not what this script generates

Add a board to the "pnums" of its series in board_list. All menus are
generated from board_list, and from uf2_board_list for the boards with a
TinyUF2 bootloader (Adafruit Metro CH32V407/V467).
The Adafruit Jaywalk and the XPU Labs Petros CH32V467 have their own functions.
"""
import argparse
import difflib
import sys
from pathlib import Path

BOARDS_TXT = Path(__file__).resolve().parents[1] / "boards.txt"

mcu_list = {
    'QingKe-V2A': {'march': 'rv32ecxw', 'mabi': 'ilp32e', 'ch_extra_lib': '-lprintf'},
    'QingKe-V2C': {'march': 'rv32ecxw_zmmul', 'mabi': 'ilp32e', 'ch_extra_lib': '-lprintf'},
    'QingKe-V3A': {'march': 'rv32imac', 'mabi': 'ilp32', 'ch_extra_lib': '-lprintf'},
    'QingKe-V4B': {'march': 'rv32imacxw', 'mabi': 'ilp32', 'ch_extra_lib': '-lprintf'},
    'QingKe-V4C': {'march': 'rv32imacxw', 'mabi': 'ilp32', 'ch_extra_lib': '-lprintf'},
    'QingKe-V4F': {'march': 'rv32imafcxw', 'mabi': 'ilp32f', 'ch_extra_lib': '-lprintfloat'},
    'QingKe-V3V': {'march': 'rv32imac', 'mabi': 'ilp32', 'ch_extra_lib': ''},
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
    'usbcdc': {
        'name': 'USB CDC Serial for CH32X033/35 (TODO)',
        'usb_flags': '-DUSBCON -DUSE_TINYUSB -DCFG_TUD_WCH_USBIP_FSDEV=1 "-I{runtime.platform.path}/libraries/Adafruit_TinyUSB_Arduino/src/arduino"'
    },
    'tinyusb_usbhs': {
        'name': 'Adafruit TinyUSB with USBHS',
        'usb_flags': '-DUSBCON -DUSE_TINYUSB -DCFG_TUD_WCH_USBIP_USBHS=1 "-I{runtime.platform.path}/libraries/Adafruit_TinyUSB_Arduino/src/arduino"'
    },
}


def uarts(n, notes={}):
    """Serial menu entries Serial1..Serial<n> and Multiple; notes: {instance: note}"""
    return [(f'serial{i}', f'Serial=Serial{i}' + (f' ({notes[i]})' if i in notes else ''),
             f'-DSERIAL_UART_INSTANCE={i}') for i in range(1, n + 1)] + \
        [('serialMulti', f'Multiple (Serial1-Serial{n})', '-DSERIAL_UART_ENABLE_ALL=1')]


# Serial menu with pinmaps:
# Using SERIAL_UART_INSTANCE=0 means board default; SERIAL_UART_INSTANCE=1 means Serial1.
# Using SERIAL_UART_PINMAP=2 means use second pinmap, eg. PIN_RX1_2.
# The Board default pinmap is used when SERIAL_UART_PINMAP=0 or undefined.
# Negative value -1 means no pinmap and don't use the board default pinmap.
def uart1_pinmaps(*pinmaps):
    """Serial1 entries for (key, label, pinmap)"""
    return [(key, f'Serial={label}', f'-DSERIAL_UART_INSTANCE=1 -DSERIAL_UART_PINMAP={pinmap}')
            for key, label, pinmap in pinmaps]


# Series, keyed by their boards.txt id.
#   series:      folder in system/ and variants/ (build.series)
#   board_name:  name of the series in the IDE's board list
#   pnums:       the boards (Board select): label, flash and ram size, mcu (mcu_list),
#                chip (build.chip, default: the board id), node (default: NODE_<id without CH32>),
#                ldscript (build.ldscript), spi (SPI on by default, with peripherals)
#   serial:      Serial menu entries (key, label, flags) between "Board Default" and "No Serial"
#   peripherals: label of "SPI enabled" in the peripheral menus (series without: no menus)
#   usb:         USB menu entries (usb_list)
#   hsi, hse:    clock menu entries in MHz; 0 is plain HSI/HSE
board_list = {
    'CH32V00x_EVT': {
        'series': 'CH32V00x',
        'board_name': 'CH32V003',
        'pnums': {
            # EVT board
            'CH32V003F4': {'label': 'CH32V003F4 TSSOP20 EVT', 'flash': 16384, 'ram': 2048, 'mcu': 'QingKe-V2A', 'spi': True},
            'CH32V003A4': {'label': 'CH32V003A4 SOP16', 'flash': 16384, 'ram': 2048, 'mcu': 'QingKe-V2A'},
            'CH32V003J4': {'label': 'CH32V003J4 SOP8', 'flash': 16384, 'ram': 2048, 'mcu': 'QingKe-V2A'},
        },
        'serial': uart1_pinmaps(('serial1', 'Serial1 (TX/RX=PD5/PD6)', -1),
                                ('serial1_2', 'Serial1_2 (TX/RX=PD6/PD5)', 2),
                                ('serial1_3', 'Serial1_3 (TX/RX=PC0/PC1)', 3)),
        'peripherals': 'enabled (F4 only)',  # board default: F4 enabled; A4/J4 disabled
        'hsi': [48, 24, 8, 4, 1.5],
        'hse': [48, 24, 8],
    },
    # including V/M 002 004 005 006 007
    'CH32VM00X_EVT': {
        'series': 'CH32VM00X',
        'board_name': 'CH32V00x/M00x',
        'pnums': {
            'CH32V002F4': {'label': 'CH32V002F4 TSSOP20/QFN20', 'flash': 16384, 'ram': 4096, 'mcu': 'QingKe-V2C', 'ldscript': 'LinkV002.ld', 'spi': True},
            # cannot have SPI enabled with I2C and UART, so board default is SPI disabled
            'CH32V002A4': {'label': 'CH32V002A4 SOP16', 'flash': 16384, 'ram': 4096, 'mcu': 'QingKe-V2C', 'ldscript': 'LinkV002.ld'},
            'CH32V002D4': {'label': 'CH32V002D4 QFN12', 'flash': 16384, 'ram': 4096, 'mcu': 'QingKe-V2C', 'ldscript': 'LinkV002.ld'},
            'CH32V002J4': {'label': 'CH32V002J4 SOP8', 'flash': 16384, 'ram': 4096, 'mcu': 'QingKe-V2C', 'ldscript': 'LinkV002.ld'},
            # EVT board
            'CH32V006K8': {'label': 'CH32V006K8 QFN32 EVT', 'flash': 63488, 'ram': 8192, 'mcu': 'QingKe-V2C', 'ldscript': 'Link.ld', 'spi': True},
            'CH32V006F8': {'label': 'CH32V006F8 TSSOP20/QFN20', 'flash': 63488, 'ram': 8192, 'mcu': 'QingKe-V2C', 'ldscript': 'Link.ld', 'spi': True},
            'CH32V006E8': {'label': 'CH32V006E8 QSOP24', 'flash': 63488, 'ram': 8192, 'mcu': 'QingKe-V2C', 'ldscript': 'Link.ld', 'spi': True},
            'CH32M007E8': {'label': 'CH32M007E8 QSOP24', 'flash': 63488, 'ram': 8192, 'mcu': 'QingKe-V2C', 'ldscript': 'Link.ld', 'spi': True, 'node': 'NODE_V007E8'},
        },
        # USART1 pinmaps TX/RX: 0=PD5/PD6 _1=PD6/PD5 _2=PD0/PD1 _3=PC0/PC1 _4=PD1/PB3 _5=PB3/PD1 _6=PC5/PC6,
        # _7=PB5/PB6, _8=PA0/PA1 _9=PA0/PC4. V002/V004: no port B => 0/1/2/3/8/9
        'serial': uart1_pinmaps(('serial1', 'Serial1 (TX/RX=PD5/PD6)', -1),
                                ('serial1_2', 'Serial1_1 (TX/RX=PD6/PD5)', 1),
                                ('serial1_3', 'Serial1_3 (TX/RX=PC0/PC1)', 3)) + [
            ('serial2', 'Serial=Serial2 (V005/6/7)', '-DSERIAL_UART_INSTANCE=2 -DSERIAL_UART_PINMAP=-1'),
            ('serialMulti', 'Dual Serial1-Serial2 (V005/6/7)', '-DSERIAL_UART_ENABLE_ALL=1 -DSERIAL_UART_PINMAP=-1'),
        ],
        'peripherals': 'enabled (F4/A4 only)',  # board default: F4/A4 enabled; D4/J4 disabled
        'hsi': [48, 24, 8, 4],  # 1.5 MHz: not yet
        'hse': [48, 24, 8],
    },
    'CH32X035_EVT': {
        'series': 'CH32X035',
        'board_name': 'CH32X035/X033',
        'pnums': {
            # EVT board
            'CH32X035G8U': {'label': 'CH32X035G8U QFN28 EVT', 'flash': 63488, 'ram': 20480, 'mcu': 'QingKe-V4C'},
            'CH32X033F8P': {'label': 'CH32X033F8P TSSOP20', 'flash': 63488, 'ram': 20480, 'mcu': 'QingKe-V4C'},
        },
        'serial': uarts(4, {3: 'X035 only'}),
        'usb': ['usbcdc'],
        'hsi': [48, 24, 16, 12, 8],
    },
    # -lprintf, CH32V10x_3V3: 3.3V power supply  CH32V10x_5V: 5V power supply
    'CH32V10x_EVT': {
        'series': 'CH32V10x',
        'board_name': 'CH32V10x',
        'pnums': {
            # EVT board
            'CH32V103R8T6': {'label': 'CH32V103R8T6 EVT', 'flash': 65536, 'ram': 20480, 'mcu': 'QingKe-V3A', 'chip': 'CH32V10x_3V3'},
        },
        'serial': uarts(3),
        'hsi': [72, 56, 48, 8],
        'hse': [72, 56, 48, 8],
    },
    'CH32V20x_EVT': {
        'series': 'CH32V20x',
        'board_name': 'CH32V20x',
        'pnums': {
            # CH32V203R-EVT-R1 CH32V203C8T6
            'CH32V203RB': {'label': 'CH32V203RB LQFP64 EVT', 'flash': 131072, 'ram': 65536, 'mcu': 'QingKe-V4C', 'chip': 'CH32V20x_D8'},
            # CH32V208W-R0 evaluation board. Flash: 448 KB like WCH's BLE projects (the BLE
            # stack alone is ~144 KB); code past the 128 KB zero-wait area runs slower.
            # WCH's OpenOCD only programs the 160 KB the chip reports (ESIG) unless
            # "wch_riscv unfreeze" follows init; past that, the verify fails.
            'CH32V208WB': {'label': 'CH32V208WBU6 QFN68 EVT', 'flash': 458752, 'ram': 65536, 'mcu': 'QingKe-V4C', 'chip': 'CH32V20x_D8W',
                           'openocd_flags': '-c "wch_riscv unfreeze"'},
            'CH32V203G8': {'label': 'CH32V203G8 QSOP28', 'flash': 65536, 'ram': 20480, 'mcu': 'QingKe-V4B', 'chip': 'CH32V20x_D6'},
            'CH32V203G6': {'label': 'CH32V203G6 QFN28', 'flash': 32768, 'ram': 10240, 'mcu': 'QingKe-V4B', 'chip': 'CH32V20x_D6'},
            # CH32V203C8T6-EVT-R0 LQFP48
            # TODO: Not supported yet: the only known other V203 EVT Board CH32V203F6P6-EVT-R0 TSSOP20.
            'CH32V203C8': {'label': 'CH32V203C8 LQFP/QFN48 EVT', 'flash': 65536, 'ram': 20480, 'mcu': 'QingKe-V4B', 'chip': 'CH32V20x_D6'},
            'CH32V203C6': {'label': 'CH32V203C6 LQFP48', 'flash': 32768, 'ram': 10240, 'mcu': 'QingKe-V4B', 'chip': 'CH32V20x_D6'},
            'CH32V203G6_ADAFRUIT_QTPY': {'label': 'Adafruit QTPy CH32V203G6', 'flash': 229376, 'ram': 10240, 'mcu': 'QingKe-V4B', 'chip': 'CH32V20x_D6'},
            'CH32V203G6_LANA_TNY': {'label': 'LANA TNY CH32V203G6', 'flash': 229376, 'ram': 10240, 'mcu': 'QingKe-V4B', 'chip': 'CH32V20x_D6'},
        },
        'serial': uarts(4, {1: 'not on F6', 3: 'only C8/RB/WB', 4: 'only C8/RB/WB'}),
        'usb': ['tinyusb_usbd', 'tinyusb_usbfs'],
        'hsi': [144, 120, 96, 72, 56, 48, 0],
        'hse': [144, 120, 96, 72, 56, 48, 0],
    },
    # -lprintfloat, CH32V30x_C: connected product_line  CH32V30x: normal product_line
    'CH32V30x_EVT': {
        'series': 'CH32V30x',
        'board_name': 'CH32V30x',
        'pnums': {
            # EVT board
            'CH32V307VCT6': {'label': 'CH32V307VCT6 EVT', 'flash': 262144, 'ram': 65536, 'mcu': 'QingKe-V4F', 'chip': 'CH32V30x_C'},
            # CH32V305F-R0 EVT board, CH32V305FBP6 (TSSOP20): the D8C class like the V307, USART1/USART3 only
            'CH32V305FBP6': {'label': 'CH32V305FBP6 EVT (CH32V305F-R0)', 'flash': 131072, 'ram': 32768, 'mcu': 'QingKe-V4F', 'chip': 'CH32V30x_C'},
        },
        'serial': uarts(8, {6: 'V303/V307', 7: 'V303/V307', 8: 'V303/V307'}),
        'usb': ['tinyusb_usbhs', 'tinyusb_usbfs'],
        'hsi': [144, 120, 96, 72, 56, 48, 0],
        'hse': [144, 120, 96, 72, 56, 48, 0],
    },
    # -lprintf
    'CH32L10x_EVT': {
        'series': 'CH32L10x',
        'board_name': 'CH32L10x',
        'pnums': {
            # EVT board
            'CH32L103C8T6': {'label': 'CH32L103C8T6 EVT', 'flash': 65536, 'ram': 20480, 'mcu': 'QingKe-V4C', 'chip': 'CH32L10x'},
        },
        'serial': uarts(4),
        'hsi': [96, 72, 56, 48, 0, 'HSI_LP'],
        'hse': [96, 72, 56, 48, 0],
    },
}

# Boards with a TinyUF2 bootloader and one variant for all boards, no EVT menus
#   variant:     build.variant in the series folder; flash, ram: sizes after the bootloader
#   hse:         HSE in MHz; clocks: {MHz: note}, the first one is the default
#   uf2:         family id, application offset (size of the bootloader), USB vendor id
#   pnums:       label, chip and USB product id (also used for discovery)
uf2_board_list = {
    'CH32V4x7_BOARDS': {
        'series': 'CH32V4x7',
        'board_name': 'CH32V4x7',
        'variant': 'ADAFRUIT_METRO',  # shared Metro configuration
        'mcu': 'QingKe-V3V',
        'flash': 491520,
        'ram': 203776,
        'extra_flags': '-DWIRE_I3C -DOPT_I2C_SLAVE=1',
        'hse': 25,
        'clocks': {100: 'hardware I2C', 200: 'I3C Wire unavailable'},
        # preserve the installed 32 KiB TinyUF2 bootloader
        'uf2': {'family': '0x7b8c32a7', 'offset': 0x8000, 'vid': '0x239A'},
        'pnums': {
            'ADAFRUIT_METRO_CH32V407': {'label': 'Adafruit Metro CH32V407', 'chip': 'CH32V407', 'pid': '0x817D',
                                       'uf2_board_id': 'Metro-CH32V407-RevA'},
            'ADAFRUIT_METRO_CH32V467': {'label': 'Adafruit Metro CH32V467', 'chip': 'CH32V467', 'pid': '0x817F',
                                       'uf2_board_id': 'Metro-CH32V467-RevA'},
        },
    },
}



def global_menus():
    lines = ['# See: https://arduino.github.io/arduino-cli/latest/platform-specification/', '',
             '# Note: menu position is alphabetical by key. xserial is before Yperi']
    groups = [[('pnum', 'Board select'), ('clock', 'Clock select'), ('usb', 'USB support (if available)'),
               ('xusb', 'USB speed (if available)'), ('xserial', 'U(S)ART select'),
               ('virtio', 'Virtual serial support')],
              [('opt', 'Optimize'), ('dbg', 'Debug symbols and core logs'),
               ('compatibility', 'Hardware compatibility'), ('rtlib', 'C Runtime Library'),
               ('upload_method', 'Upload method')],
              [('YperiADC', 'ADC Module'), ('YperiUART', 'UART Module'), ('YperiSPI', 'SPI Module'),
               ('YperiI2C', 'I2C Module'), ('YperiTimer', 'Hardware Timer')]]
    return lines + ['\n\n'.join('\n'.join(f'menu.{k}={v}' for k, v in g) for g in groups)]


def header(name, s):
    return ['#' * 78,
            f'##{name} Board',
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
    for pid, p in s['pnums'].items():
        mcu = mcu_list[p['mcu']]
        menu = f'{name}.menu.pnum.{pid}'
        lines = [
            f'{menu}={p["label"]}',
            f'{menu}.node={p.get("node", pid.replace("CH32", "NODE_"))}',
            f'{menu}.upload.maximum_size={p["flash"]}',
            f'{menu}.upload.maximum_data_size={p["ram"]}',
            f'{menu}.build.mcu={p["mcu"]}',
            f'{menu}.build.board={pid}',
            f'{menu}.build.series={s["series"]}',
            f'{menu}.build.variant={s["series"]}/{pid}',
            f'{menu}.build.chip={p.get("chip", pid)}',
            f'{menu}.build.march={mcu["march"]}',
            f'{menu}.build.mabi={mcu["mabi"]}',
            f'{menu}.build.math_lib_gcc=-lm',
            f'{menu}.build.IQ_math_RV32=',
            f'{menu}.build.ch_extra_lib={mcu["ch_extra_lib"]}',
        ]
        if 'ldscript' in p:
            lines.append(f'{menu}.build.ldscript={p["ldscript"]}')
        if 'openocd_flags' in p:
            lines.append(f'{menu}.upload.openocd_flags={p["openocd_flags"]}')
        if 'peripherals' in s:
            lines.append(f'{menu}.build.spi_default=' + ('-DSPI_MODULE_ENABLED' if p.get('spi') else ''))
        blocks.append('\n'.join(lines))
    return ['\n\n'.join(blocks)]


def serial(name, s):
    menu = f'{name}.menu.xserial'
    entries = [('boardDefault', 'Serial=Board Default', '-DSERIAL_UART_INSTANCE=0')] + s['serial'] + \
        [('none', 'No Serial (smallest sketch)', '-DHWSERIAL_NONE')]
    lines = ['# Serial port selection']
    for key, label, flags in entries:
        lines += [f'{menu}.{key}={label}', f'{menu}.{key}.build.serial_flags={flags}']
    return lines


def peripherals(name, s):
    if 'peripherals' not in s:
        return []

    def module(peri, choices):
        menu = f'{name}.menu.Yperi{peri}'
        return '\n'.join(f'{menu}.{key}={label}\n{menu}.{key}.build.peri{peri}={flags}'
                         for key, label, flags in choices)

    def on_off(peri, flag):
        return module(peri, [('enable', 'enabled (default)', flag), ('disable', 'disabled', '')])

    # -DIDE_MENU_PERIPHERALS disables any definitions made in the variant header
    return ['# Peripherals Options',
            f'{name}.build.periIDE=-DIDE_MENU_PERIPHERALS',
            '',
            '\n\n'.join([
                on_off('ADC', '-DADC_MODULE_ENABLED'),
                on_off('UART', '-DUART_MODULE_ENABLED'),
                module('SPI', [('auto', 'Board default', '{build.spi_default}'),
                               ('enable', s['peripherals'], '-DSPI_MODULE_ENABLED'),
                               ('disable', 'disabled', '')]),
                module('I2C', [('enable', 'enabled (default)', '-DI2C_MODULE_ENABLED -DOPT_I2C_SLAVE=1'),
                               ('disableslave', 'I2C slave disabled', '-DI2C_MODULE_ENABLED -DOPT_I2C_SLAVE=0'),
                               ('disable', 'I2C disabled', '')]),
                on_off('Timer', '-DTIM_MODULE_ENABLED'),
            ])]


def usb(name, s):
    if 'usb' not in s:
        return []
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
        for f in s.get(src.lower(), []):
            if f == 0:
                lines += [f'{menu}.{src}={src} {label}',
                          f'{menu}.{src}.build.flags.clock=-DSYSCLK_FREQ_{src}={src}_VALUE -DF_CPU={src}_VALUE']
            elif f == 'HSI_LP':
                lines += [f'{menu}.HSI_LP=HSI_LP {label}',
                          f'{menu}.HSI_LP.build.flags.clock=-DSYSCLK_FREQ_HSI_LP=HSI_LP_VALUE -DF_CPU=HSI_LP_VALUE']
            else:
                key, hz = str(f).replace('.', ''), int(f * 1000000)  # 1.5 MHz: 15MHz_HSI, SYSCLK_FREQ_1_5MHz_HSI
                lines += [f'{menu}.{key}MHz_{src}={f}MHz {label}',
                          f'{menu}.{key}MHz_{src}.build.flags.clock=-DSYSCLK_FREQ_{str(f).replace(".", "_")}MHz_{src}={hz} -DF_CPU={hz}']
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


def compatibility(name, s):
    menu = f'{name}.menu.compatibility'
    return ['# Compatibility mode',
            f'{menu}.disabled=Disabled (default)',
            f'{menu}.disabled.build.flags.compatibility=',
            f'{menu}.enabled=Enabled (may use more program space)',
            f'{menu}.enabled.build.flags.compatibility=-DENSURE_COMPATIBILITY']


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


def make_boards_txt():
    blocks = ['\n'.join(global_menus())]
    for name, s in board_list.items():
        for section in (header, pnum, serial, peripherals, usb, upload, clock, opt, dbg, compatibility, rtlib):
            lines = section(name, s)
            if lines:
                blocks.append('\n'.join(lines))
    for name, s in uf2_board_list.items():
        blocks += ['\n'.join(lines) for lines in uf2_boards(name, s)]
    blocks += ['\n'.join(lines) for lines in jaywalk_board()]
    blocks += ['\n'.join(lines) for lines in petros_board()]
    # blocks are separated by two empty lines
    return '\n\n\n'.join(blocks) + '\n'


def uf2_touch(menu):
    # TinyUF2 reappears as a disk, so the uploader waits for the matching drive.
    return [f'{menu}.upload.use_1200bps_touch.windows=true', f'{menu}.upload.wait_for_upload_port=false']


def jaywalk_board():
    """The upload method selects both the V203 flash layout and the file format."""
    name = 'adafruit_jaywalk'
    variant = 'CH32V203G6_ADAFRUIT_JAYWALK'
    mcu = mcu_list['QingKe-V4B']
    settings = {
        'name': 'Adafruit Jaywalk',
        'vid.0': '0x239A', 'pid.0': '0x8189',
        'build.core': 'arduino', 'build.series': 'CH32V20x', 'build.chip': 'CH32V203',
        'build.board': variant, 'build.variant': f'CH32V20x/{variant}',
        'build.variant_h': f'variant_{variant}.h',
        'build.mcu': 'QingKe-V4B', 'build.march': mcu['march'], 'build.mabi': mcu['mabi'],
        'build.ch_extra_lib': mcu['ch_extra_lib'], 'build.math_lib_gcc': '-lm', 'build.IQ_math_RV32': '',
        'build.f_cpu': 96000000, 'build.flags.clock': '-DSYSCLK_FREQ_96MHz_HSI=96000000 -DF_CPU=96000000',
        'build.usb_flags': usb_list['tinyusb_usbd']['usb_flags'],
        'build.serial_flags': '-DSERIAL_UART_INSTANCE=1',
        # Use the reset-time UID for TinyUSB_Port_GetSerialNumber(uint8_t*).
        'build.flags.ldflags': '--specs=nano.specs --specs=nosys.specs -Wl,--defsym=__FLASH_ORIGIN={build.flash_offset}'
                              ' -Wl,--defsym=_Z28TinyUSB_Port_GetSerialNumberPh=jaywalkUsbSerial',
        'upload.maximum_size': 224 * 1024, 'upload.maximum_data_size': 10 * 1024,
    }
    base = ['#' * 78, '## Adafruit Jaywalk', ''] + [f'{name}.{k}={v}' for k, v in settings.items()]
    # Default to the installed 16 KiB TinyUF2 bootloader. The WCH tools use
    # the full flash at address zero for factory provisioning and recovery.
    menu = f'{name}.menu.upload_method.uf2'
    uf2 = [f'{menu}=TinyUF2 (USB drive)', f'{menu}.upload.tool=uf2', f'{menu}.upload.tool.default=uf2',
           *uf2_touch(menu),
           f'{menu}.upload.protocol=', f'{menu}.build.board={variant}_UF2',
           f'{menu}.build.flash_offset=0x4000', f'{menu}.upload.maximum_size={208 * 1024}',
           f'{menu}.build.uf2_family=0x699b62ec', f'{menu}.build.preferred_out_format=uf2',
           f'{menu}.build.uf2_board_id=CH32V203G6-Adafruit-DAP-UART-v1',
           f'{menu}.recipe.objcopy.uf2.pattern={{tools.uf2.convert.pattern}}']
    uf2.append(f'{menu}.build.flags.ldflags={settings["build.flags.ldflags"]} '
               '"-Wl,--section-ordering-file={build.variant.path}/usb_fast.ld"')
    return [base, opt(name, {}), dbg(name, {}), compatibility(name, {}), uf2, upload(name, {})]


def petros_board():
    """XPU Labs Petros CH32V467: CH32V467WEU6, 25 MHz crystal, uploads and debugs
    through its on-board WCH-LinkE (no bootloader, sketch at 0)."""
    name = 'xpulabs_petros_ch32v467'
    variant = 'XPULABS_PETROS_CH32V467'
    mcu = mcu_list['QingKe-V3V']

    def clock_flags(mhz):
        return f'-DF_CPU={mhz}000000 -DHSE_VALUE=25000000'

    settings = {
        'name': 'XPU Labs Petros CH32V467',
        'build.core': 'arduino', 'build.series': 'CH32V4x7', 'build.chip': 'CH32V467',
        'build.board': variant, 'build.variant': f'CH32V4x7/{variant}',
        'build.variant_h': f'variant_{variant}.h',
        'build.mcu': 'QingKe-V3V', 'build.march': mcu['march'], 'build.mabi': mcu['mabi'],
        'build.ch_extra_lib': mcu['ch_extra_lib'], 'build.math_lib_gcc': '-lm', 'build.IQ_math_RV32': '',
        'build.f_cpu': 100000000, 'build.flags.clock': clock_flags(100),
        'build.extra_flags': '-DWIRE_I3C -DOPT_I2C_SLAVE=1',
        'build.usb_flags': '',
        'upload.maximum_size': 524288, 'upload.maximum_data_size': 203776,
        'debug.tool': 'gdb-WCH_LinkE',
    }
    base = ['#' * 78, '## XPU Labs Petros CH32V467', ''] + [f'{name}.{k}={v}' for k, v in settings.items()]
    menu = f'{name}.menu.clock'
    clocks = ['# Clock Select'] + [
        line for mhz, note in ((100, 'hardware I2C'), (200, 'I3C Wire unavailable')) for line in (
            f'{menu}.{mhz}MHz={mhz} MHz ({note})',
            f'{menu}.{mhz}MHz.build.f_cpu={mhz}000000',
            f'{menu}.{mhz}MHz.build.flags.clock={clock_flags(mhz)}')]
    menu = f'{name}.menu.usb'
    # TinyUSB on USBHS1 (the CH32V4x7 port needs no CFG_TUD_WCH_USBIP_* define)
    usb_menu = ['# USB support', f'{menu}.none=None', f'{menu}.none.build.usb_flags=',
                f'{menu}.tinyusb_usbhs1=Adafruit TinyUSB on USBHS1',
                f'{menu}.tinyusb_usbhs1.build.usb_flags=-DUSBCON -DUSE_TINYUSB '
                '"-I{runtime.platform.path}/libraries/Adafruit_TinyUSB_Arduino/src/arduino"']
    # Board Default is the variant's BOARD_DEFAULT_SERIAL (USART1); Multiple
    # enables every port with PIN_SERIALn_RX/TX in the variant: USART1 and USART2
    # (USART3's PB10/PB11 are Wire)
    serial_menu = serial(name, {'serial': [
        ('serial1', 'Serial=Serial1 (WCH-LinkE, PA9/PA10)', '-DSERIAL_UART_INSTANCE=1'),
        ('serial2', 'Serial=Serial2 (PA2/PA3)', '-DSERIAL_UART_INSTANCE=2'),
        ('serialMulti', 'Multiple (Serial1-Serial2)', '-DSERIAL_UART_ENABLE_ALL=1')]})
    return [base, clocks, usb_menu, serial_menu, upload(name, {}), opt(name, {}), dbg(name, {}),
            rtlib(name, {})]


def uf2_boards(name, s):
    mcu, uf2 = mcu_list[s['mcu']], s['uf2']

    def clock_flags(mhz):
        return f'-DF_CPU={mhz}000000 -DHSE_VALUE={s["hse"]}000000'

    default_mhz = next(iter(s['clocks']))
    settings = {
        'build.core': 'arduino',
        'build.series': s['series'],
        'build.variant': f'{s["series"]}/{s["variant"]}',
        'build.variant_h': f'variant_{s["variant"]}.h',
        'build.mcu': s['mcu'],
        'build.march': mcu['march'],
        'build.mabi': mcu['mabi'],
        'build.f_cpu': f'{default_mhz}000000',
        'build.flags.clock': clock_flags(default_mhz),
        'build.flags.optimize': '-Os',
        'build.flags.debug': '-DNDEBUG',
        'build.flags.ldflags': f'--specs=nano.specs --specs=nosys.specs -Wl,--defsym=__FLASH_ORIGIN={uf2["offset"]:#x}',
        'build.math_lib_gcc': '-lm',
        'build.ch_extra_lib': mcu['ch_extra_lib'],
        'build.IQ_math_RV32': '',
        'build.serial_flags': '-DSERIAL_UART_INSTANCE=1',
        'build.extra_flags': s['extra_flags'],
        'build.vid': uf2['vid'],
        'build.usb_flags': '-DUSBCON -DUSE_TINYUSB -DUSB_VID={build.vid} -DUSB_PID={build.pid} '
                           '"-I{runtime.platform.path}/libraries/Adafruit_TinyUSB_Arduino/src/arduino"',
        'build.flash_offset': f'{uf2["offset"]:#x}',
        'build.uf2_family': uf2['family'],
        'build.preferred_out_format': 'uf2',
        'upload.maximum_size': s['flash'],
        'upload.maximum_data_size': s['ram'],
    }
    blocks = [['#' * 78, f'##{name} Board', '',
               f'{name}.name={s["board_name"]}', f'{name}.build.board={name}', f'{name}.debug.tool=',
               ] + [f'{name}.{k}={v}' for k, v in settings.items()]]
    # USB discovery identifies the family; choose the fitted chip in Board select
    blocks.append([f'{name}.{k}.{i}={v}' for i, p in enumerate(s['pnums'].values())
                   for k, v in (('vid', uf2['vid']), ('pid', p['pid']))])
    menu = f'{name}.menu.clock'
    blocks.append(['# Clock Select'] + [
        line for mhz, note in s['clocks'].items() for line in (
            f'{menu}.{mhz}MHz={mhz} MHz ({note})',
            f'{menu}.{mhz}MHz.build.f_cpu={mhz}000000',
            f'{menu}.{mhz}MHz.build.flags.clock={clock_flags(mhz)}')])
    blocks.append(compatibility(name, s))
    menu = f'{name}.menu.upload_method.uf2'
    blocks.append(['# Upload menu',
                   f'{menu}=TinyUF2 (USB drive)',
                   f'{menu}.upload.tool=uf2',
                   f'{menu}.upload.tool.default=uf2',
                   *uf2_touch(menu),
                   f'{menu}.upload.protocol=',
                   f'{menu}.recipe.objcopy.uf2.pattern={{tools.uf2.convert.pattern}}'])
    for pid, p in s['pnums'].items():
        menu = f'{name}.menu.pnum.{pid}'
        blocks.append([f'{menu}={p["label"]}', f'{menu}.build.board={pid}',
                       f'{menu}.build.chip={p["chip"]}', f'{menu}.build.pid={p["pid"]}',
                       f'{menu}.build.uf2_board_id={p["uf2_board_id"]}'])
    return blocks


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

