# PlatformIO: link WCH's BLE stack for the board's chip, src/<core>/libwchble.a
# (the folder that Arduino's precompiled=true takes: build.mcu in boards.txt)
import os

Import("env")
try:
    Import("pio_lib_builder")
    lib_dir = pio_lib_builder.path
except Exception:
    lib_dir = Dir(".").srcnode().abspath

mcu = env.BoardConfig().get("build.mcu", "").lower()
folder = "QingKe-V4A" if mcu.startswith("ch58") else "QingKe-V4C"

# only the library's environment: PlatformIO runs this script for every library
# it finds, and passes LIBPATH/LIBS on to the program only for the libraries a
# sketch uses
env.Append(LIBPATH=[os.path.join(lib_dir, "src", folder)], LIBS=["wchble"])
