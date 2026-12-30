# Copyright 2023-present Maximilian Gerhardt <maximilian.gerhardt@rub.de>
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#    http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""
Arduino

Arduino Wiring-based Framework allows writing cross-platform software to
control devices attached to a wide range of Arduino boards to create all
kinds of creative coding, interactive objects, spaces or physical experiences.

http://arduino.cc/en/Reference/HomePage
"""

from os import listdir
from os.path import isdir, isfile, join
import sys

from SCons.Script import DefaultEnvironment

IS_MAC = sys.platform.startswith("darwin")

env = DefaultEnvironment()
platform = env.PioPlatform()
board = env.BoardConfig()
mcu = board.get("build.mcu")
variant_h = board.get("build.arduino.ch32-community.variant_h", "")
if not variant_h:
    sys.stderr.write(
        "Error: board %s has no variant for this core. Set "
        "board_build.arduino.ch32-community.variant and .variant_h in platformio.ini.\n"
        % board.get("name", mcu))
    env.Exit(1)

FRAMEWORK_DIR = platform.get_package_dir("framework-arduino-ch32-community")
assert isdir(FRAMEWORK_DIR)


def get_chip_series() -> str:
    """The folder in system/ for the board, e.g. CH32V20x for build.series ch32v203."""
    # The V002/V004/V005/V006/V007 and M007 share one SDK, unlike the V003
    if mcu.startswith("ch32m00") or (mcu.startswith("ch32v00") and not mcu.startswith("ch32v003")):
        return "CH32VM00X"
    series = board.get("build.series", "").lower()
    folders = {name.lower(): name for name in listdir(join(FRAMEWORK_DIR, "system"))}
    # the series itself (ch32x035, ch32v4x7) or its family (ch32v203 -> CH32V20x)
    for candidate in (series, series[:-1] + "x"):
        if candidate in folders:
            return folders[candidate]
    sys.stderr.write("Error: the Arduino core has no system folder for series %s\n" % series)
    env.Exit(1)


chip_series = get_chip_series()

machine_flags = [
    "-march=%s" % board.get("build.march"),
    "-mabi=%s" % board.get("build.mabi"),
    "-msmall-data-limit=8",
    "-msave-restore",
]

env.Append(
    ASFLAGS=machine_flags,
    ASPPFLAGS=[
        "-x", "assembler-with-cpp"
    ],

    CFLAGS=[
        "-std=gnu99"
    ],

    CCFLAGS=machine_flags + [
        "-Os",
        "-Wall",
        "-fmessage-length=0",
        "-fsigned-char",
        "-ffunction-sections",
        "-fdata-sections",
        "-fno-common",
        #"-flto",
    ],

    CXXFLAGS=[
        "-fno-threadsafe-statics",
        "-fno-rtti",
        "-fno-exceptions",
        "-fno-use-cxa-atexit",
        "-fpermissive",
        "-std=gnu++17"
    ],

    LINKFLAGS=machine_flags + [
        "-Os",
        "-fmessage-length=0",
        "-fsigned-char",
        "-ffunction-sections",
        "-fdata-sections",
        "-fno-common",
        "-Wl,--gc-sections",
        #"-flto",
        "--specs=nosys.specs",
        "--specs=nano.specs",
        "-nostartfiles",
        '-Wl,-Map="%s"' % join("${BUILD_DIR}", "${PROGNAME}.map"),
        # as in platform.txt: psram.cpp wraps these
        "-Wl,--wrap=_free_r,--wrap=_realloc_r",
        # the CH32V20x and CH32V4x7 linker scripts take the memory sizes from these
        "-Wl,--defsym=__FLASH_SIZE=%s" % str(board.get("upload.maximum_size", 0)),
        # The RAM the linker script may use: the chip's SRAM without the part
        # the script puts in front of its RAM origin (CH32V4x7: the first 1 KB,
        # 0x20000000-0x200003FF, for the vector stack), as upload.maximum_data_size
        # in boards.txt
        "-Wl,--defsym=__RAM_SIZE=%d" % (int(board.get("upload.maximum_ram_size", 0))
                                        - int(board.get("upload.ram_reserved_size", 0))),
    ],

    CPPDEFINES= [
        ("ARDUINO", 10808),
        ("ARDUINO_ARCH_CH32V"),
        ("ARDUINO_ARCH_CH32"),
        ("VARIANT_H", env.StringifyMacro(variant_h)),
        chip_series,
        "NDEBUG",
        ("F_CPU", "$BOARD_F_CPU")
    ],

    # LIBS is handled in _LIBFLAGS below

    LIBSOURCE_DIRS=[
        join(FRAMEWORK_DIR, "libraries")
    ],

    CPPPATH=[
        join(FRAMEWORK_DIR, "libraries", "Network", "lwip", "src", "include"),
        join(FRAMEWORK_DIR, "cores", "arduino"),
        join(FRAMEWORK_DIR, "cores", "arduino", "avr"),
        join(FRAMEWORK_DIR, "cores", "arduino", "ch32"),
        join(FRAMEWORK_DIR, "cores", "arduino", "ch32", "lib"),
        join(FRAMEWORK_DIR, "system", chip_series, "USER"),
        join(FRAMEWORK_DIR, "system", chip_series, "SRC", "Core"),
        join(FRAMEWORK_DIR, "system", chip_series, "SRC", "Debug"),
        join(FRAMEWORK_DIR, "system", chip_series, "SRC", "Startup"),
        join(FRAMEWORK_DIR, "system", chip_series, "SRC", "Peripheral", "inc"),
        join(FRAMEWORK_DIR, "system", chip_series, "SRC", "Peripheral", "src"),
    ],
)
# Sketches behind a bootloader (the Metro CH32V4x7's TinyUF2 in the first
# 32 KB): link them at upload.offset_address, as build.flash_offset does in
# boards.txt. The CH32V4x7 Link.ld takes the origin from __FLASH_ORIGIN;
# upload.maximum_size is then the flash behind the bootloader.
flash_offset = str(board.get("upload.offset_address", ""))
try:
    int(flash_offset, 0)
except ValueError:
    flash_offset = ""  # not set, or a symbolic upload address ("flash")
if flash_offset:
    env.Append(LINKFLAGS=["-Wl,--defsym=__FLASH_ORIGIN=%s" % flash_offset])

# Use exact same size regexes as the real core
env.Replace(
    SIZEPROGREGEXP=r"^(?:\.text|\.data|\.rodata|\.highcode)\s+([0-9]+).*",
    # excludes stack
    SIZEDATAREGEXP=r"^(?:\.data|\.bss|\.noinit)\s+(\d+).*",
)

def configure_usb_flags(cpp_defines):
    if any([x in cpp_defines for x in ("PIO_FRAMEWORK_ARDUINO_USBD", "PIO_FRAMEWORK_ARDUINO_USBFS", "PIO_FRAMEWORK_ARDUINO_USBHS")]):
        env.Append(CPPPATH=[join(
            FRAMEWORK_DIR, "libraries", "Adafruit_TinyUSB_Arduino", "src", "arduino")])
        # automatically build with lib_archive = no to make weak linking work, needed for TinyUSB
        env_section = "env:" + env["PIOENV"]
        platform.config.set(env_section, "lib_archive", False)
    else:
        return  # nothing to do, bye
    if "PIO_FRAMEWORK_ARDUINO_USBD" in cpp_defines:
        env.Append(CPPDEFINES=[("CFG_TUD_WCH_USBIP_FSDEV", 1)])
    elif "PIO_FRAMEWORK_ARDUINO_USBFS" in cpp_defines:
        env.Append(CPPDEFINES=[("CFG_TUD_WCH_USBIP_USBFS", 1)])
    elif "PIO_FRAMEWORK_ARDUINO_USBHS" in cpp_defines and chip_series != "CH32V4x7":
        # not on the CH32V4x7: TinyUSB's port has its own USBHS1 code for it,
        # and this macro selects the CH32V30x clock setup, which does not
        # compile there (boards.txt does not set it either)
        env.Append(CPPDEFINES=[("CFG_TUD_WCH_USBIP_USBHS", 1)])
    # in any case, add standard flags
    usb_manufacturer = board.get(
        "build.arduino.ch32-community.usb_manufacturer", board.get("vendor", "WCH"))
    usb_product = board.get(
        "build.arduino.ch32-community.usb_product", board.get("name", "CH32V"))
    env.Append(CPPDEFINES=[
        "USBCON",
        "USE_TINYUSB",
        ("USB_MANUFACTURER", '\\"%s\\"' % usb_manufacturer),
        ("USB_PRODUCT", '\\"%s\\"' % usb_product),
    ])
    # USB IDs only from the arduino.ch32-community section (board_build.arduino.
    # ch32-community.usb_vid/usb_pid). Not from build.hwids: those identify the
    # upload probe (WCH-Link 1A86:8010 for most boards), and a sketch using them
    # gets the WCH-Link driver on Windows and shows up as a second probe.
    # Without them TinyUSB uses its default IDs, as in the Arduino IDE.
    usb_vid = board.get("build.arduino.ch32-community.usb_vid", "")
    usb_pid = board.get("build.arduino.ch32-community.usb_pid", "")
    if usb_vid:
        env.Append(CPPDEFINES=[("USB_VID", usb_vid)])
    if usb_pid:
        env.Append(CPPDEFINES=[("USB_PID", usb_pid)])

#
# Process configuration flags
#
cpp_defines = env.Flatten(env.get("CPPDEFINES", []))
# Ignore TinyUSB automatically if not active without requiring ldf_mode = chain+
if not any([x in cpp_defines for x in ("PIO_FRAMEWORK_ARDUINO_USBD", "PIO_FRAMEWORK_ARDUINO_USBFS", "PIO_FRAMEWORK_ARDUINO_USBHS")]):
    env_section = "env:" + env["PIOENV"]
    ignored_libs = platform.config.get(env_section, "lib_ignore", [])
    if not "Adafruit TinyUSB Library" in ignored_libs:
        ignored_libs.append("Adafruit TinyUSB Library")
    platform.config.set(env_section, "lib_ignore", ignored_libs)
else:
    # one of those macros was activated. explicitly add it to library dependencies.
    env_section = "env:" + env["PIOENV"]
    set_libs = platform.config.get(env_section, "lib_deps", [])
    if not "Adafruit TinyUSB Library" in set_libs:
        set_libs.append("Adafruit TinyUSB Library")
    platform.config.set(env_section, "lib_deps", set_libs)

# configure USB stuff
configure_usb_flags(cpp_defines)

#
# Target: Build Core Library
#

libs = []

variant = board.get("build.arduino.ch32-community.variant", board.get("build.variant", ""))
if variant != "":
    variants_dir = join(
        "$PROJECT_DIR", board.get("build.variants_dir")) if board.get(
            "build.variants_dir", "") else join(FRAMEWORK_DIR, "variants")
    env.Append(
        CPPPATH=[
            join(variants_dir, variant)
        ]
    )
    # The linker script of the variant (e.g. LinkV002.ld for the CH32V002,
    # like build.ldscript in boards.txt), unless the board sets its own.
    if not board.get("build.ldscript", ""):
        ldscript = board.get("build.arduino.ch32-community.ldscript", "Link.ld")
        env.Replace(LDSCRIPT_PATH=join(FRAMEWORK_DIR, "system", chip_series, "SRC", "Ld", ldscript))
        if not isfile(env.subst(env["LDSCRIPT_PATH"])):
            sys.stderr.write("Error: Cannot find linker script %s\n" % env.subst(env["LDSCRIPT_PATH"]))
            env.Exit(1)
    env.BuildSources(
        join("$BUILD_DIR", "FrameworkArduinoVariant"),
        join(variants_dir, variant)
    )

# Startup files and debug.c require this to be built using BuildSources or with -Wl,-whole-archive
pre_libs = "-lprintf" if not IS_MAC else ""
env.Prepend(_LIBFLAGS="%s -Wl,--whole-archive " % pre_libs)
env.Append(_LIBFLAGS=" -Wl,--no-whole-archive -lc")

libs.append(env.BuildLibrary(
    join("$BUILD_DIR", "FrameworkArduino"),
    join(FRAMEWORK_DIR, "cores", "arduino"),
))

env.Prepend(LIBS=libs)
