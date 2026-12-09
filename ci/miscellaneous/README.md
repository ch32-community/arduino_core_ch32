# Miscellaneous compiler coverage

Run `python tools/build_examples.py Miscellaneous` from the repository checkout.
The `Miscellaneous - Compile Sketches` workflow step runs this same suite.

`tools/miscellaneous_builds.py` supplies the build list to both example CI and
the MemBrowse target generator. It selects these representative processors from
`boards.txt`, using the largest package/peripheral set in each family:

| Family | Processor |
| --- | --- |
| V00x | CH32V003F4 |
| VM00X | CH32V006K8, plus CH32V002F4 for small-device I2C coverage |
| X035 | CH32X035G8U |
| V10x | CH32V103R8T6 |
| V20x | CH32V203RB |
| V30x | CH32V307VCT6 |
| L10x | CH32L103C8T6 |
| V4x7 | ADAFRUIT_METRO_CH32V407, ADAFRUIT_METRO_CH32V467 |

The suite has 68 configurations and runs up to four concurrently. Smaller
package variants and alternate boards such as QTPy and LANA TNY are excluded,
except for the X035 USB builds below, which also cover the Seeed Studio XIAO
CH32X035.

Edit `BUILD_CASES` near the top of `tools/miscellaneous_builds.py` to change the
sketches and compiler configurations. `DEFAULT_BOARD_OPTIONS` sets optimization
and debug options for all cases; each case can override them. For example, add:

```python
{
    'label': 'O2_TIM',
    'sketch': 'ci/libraries/ArduinoFadeExample',
    'peripherals': ['TIM'],
    'board_options': {'opt': 'o2lto'},  # -O2 with LTO
    'extra_flags': ['-DMY_DEFINE=1'],  # additional C/C++ compiler flags
},
```

`peripherals: []` disables all optional peripheral modules. Supported modules
are ADC, DAC, UART, SPI, I2C, and TIM (subject to processor support). Optional
`processors` restricts a case to specific selected processors. `each_serial: True`
expands it for every supported serial port, substituting `{port}` in the label.
Use `build_properties` for other Arduino properties, such as
`{'compiler.cpp.std': 'gnu++17'}`. Give each configuration a unique label; changing
flags does not automatically change the label. CI and MemBrowse share this list.

| Sketch | Configuration | Processors |
| --- | --- | --- |
| HeapAllocation | `-Os`, LTO, no optional peripherals | CH32V467 only; other processors skipped via `.skip.txt` |
| ArduinoBlinkExample | `-Os`, LTO, no optional peripherals | All selected processors |
| ArduinoFadeExample | `-Os`, LTO, only TIM | All selected processors |
| i2c_scanner | `-Os`, LTO, only I2C and UART | V003 and V002 |
| SimpleSerialRead | `-Os`, LTO, only UART, each supported Serial selection | All selected processors |
| USBSerial | `-Os`, LTO, 48 MHz, USB CDC Serial (`usbfs_x035` stack) | CH32X035G8U, XIAO_CH32X035 |
| i2c_scanner | `-Os`, LTO, XIAO defaults (USB CDC, I2C1 on PC18/PC19) | XIAO_CH32X035 |

Serial ports are discovered from each variant's `PIN_SERIALn_RX` and
`PIN_SERIALn_TX` definitions. Family menu choices that a processor does not
support are excluded (for example Serial2 on V002 and Serial3 on X033).
V003 has no serial menu, so its only UART is selected with a compiler definition.

HeapAllocation is for CH32V467 only and checks ordinary malloc/calloc/realloc/free
along with PSRAM allocation. Its `.skip.txt` excludes unsupported processors from
the example CI builds. The shared build cases include the Metro CH32V467.

The suite force-includes `ci/miscellaneous/peripherals.h` in each C/C++ source
file. This loads the original variant, clears its default module definitions,
and enables only the requested modules via `CI_ENABLE_*` compiler definitions.
Variant files are unchanged. Builds retain debug symbols for memory analysis.
USB retains each board's default setting; it is enabled on the Metro V4x7 boards.
The X035 USB builds are listed after the Metro builds in
`tools/miscellaneous_builds.py`. They select USB CDC explicitly and keep each
board's peripheral defaults. The XIAO builds use its default 16K TinyUF2 flash
layout, so they link at 0x4000 and produce a `.uf2`.

MemBrowse report and onboarding workflows include the suite automatically.
The report workflow processes it as the `Miscellaneous` group. MemBrowse target
names group configurations by sketch, for example:

```
Miscellaneous/SimpleSerialRead/CH32V307VCT6_Serial3
Miscellaneous/ArduinoBlinkExample/CH32V003F4_LTO_NoPeripherals
Miscellaneous/i2c_scanner/CH32V002F4_LTO_I2C_UART
```

Uploads using these names create new targets; reports previously uploaded under
the old names remain there. Build artifact directories are unchanged.
