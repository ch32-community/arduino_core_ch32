<div align="center">

# Arduino Core for CH32

**Write Arduino sketches for WCH's low-cost RISC-V microcontrollers.**
Community-maintained, Arduino IDE 2.x ready.

[![Compile examples](https://img.shields.io/github/actions/workflow/status/ch32-community/arduino_core_ch32/compile_examples.yml?branch=main&style=flat-square&label=compile%20examples)](https://github.com/ch32-community/arduino_core_ch32/actions/workflows/compile_examples.yml)
[![Stars](https://img.shields.io/github/stars/ch32-community/arduino_core_ch32?style=flat-square)](https://github.com/ch32-community/arduino_core_ch32/stargazers)
[![Issues](https://img.shields.io/github/issues/ch32-community/arduino_core_ch32?style=flat-square)](https://github.com/ch32-community/arduino_core_ch32/issues)
[![Pull requests](https://img.shields.io/github/issues-pr/ch32-community/arduino_core_ch32?style=flat-square)](https://github.com/ch32-community/arduino_core_ch32/pulls)
[![Last commit](https://img.shields.io/github/last-commit/ch32-community/arduino_core_ch32?style=flat-square)](https://github.com/ch32-community/arduino_core_ch32/commits/main)
[![MemBrowse](https://membrowse.com/badge.svg)](https://membrowse.com/public/ch32-community/arduino_core_ch32)

[Install](#-installation) · [Supported boards](#-supported-boards) · [Platform setup](#-platform-setup) · [Contributing](#-contributing) · [Get help](#-getting-help)

</div>

---

## About

This project brings the CH32 family of RISC-V microcontrollers to the Arduino IDE, so you can use the familiar `setup()` / `loop()` workflow, Arduino-style APIs and your favourite libraries on cheap, capable WCH chips.

The original core was published by WCH ([openwch/arduino_core_ch32](https://github.com/openwch/arduino_core_ch32)) but is no longer actively maintained. **This repository is the community continuation:** we're keeping it building, fixing bugs, reviewing pull requests and extending support for more chips and peripherals.

### What's inside

| Component | What it does |
| :-- | :-- |
| [Arduino core](https://github.com/ch32-community/arduino_core_ch32) | Arduino API implementation, variants and libraries for CH32 |
| [openocd_wch](https://github.com/ch32-community/openocd_wch) | OpenOCD build that uploads and debugs over WCH-LinkE |
| riscv-gcc ([Win](https://github.com/ch32-community/wch_gcc_windows), [Mac](https://github.com/ch32-community/wch_gcc_macos), [Linux](https://github.com/ch32-community/wch_gcc_linux)) | Toolchain with WCH's custom half-word/byte compression extensions and hardware stack push/pop |

## 🚀 Installation

> **Requires Arduino IDE 2.0 or newer.**

1. Open **File → Preferences** (or **Arduino IDE → Settings** on macOS).
2. Paste this URL into **Additional boards manager URLs**:

   ```
   https://github.com/ch32-community/board_manager_files/raw/main/package_ch32-community_index.json
   ```

3. Open **Tools → Board → Boards Manager**, search for **ch32**, and click **Install**.
4. Pick your board under **Tools → Board**, choose how to upload under **Tools → Upload method** (see below), and hit **Upload**.

Linux and macOS need a one-time extra step. See [Platform setup](#-platform-setup).

### Upload methods

| Method | What you need | Boards |
| :-- | :-- | :-- |
| **WCH-SWD** | A **WCH-LinkE** programmer wired to the chip's SWIO/SWD pins. Uploads with OpenOCD. | All except the Metro CH32V407/467 |
| **WCH-ISP** | Only a USB cable to a chip with USB, started in WCH's built-in ISP bootloader (how depends on the board, often a BOOT0 button or jumper held during reset). Uploads with [wchisp](https://github.com/ch32-rs/wchisp). | All except the Metro CH32V407/467 |
| **TinyUF2 (USB drive)** | Only a USB cable, plus the TinyUF2 bootloader on the board. Double-tap RESET and select the board's USB drive as the port. On Windows you can select the board's COM port instead and the upload resets it into the bootloader. | Adafruit Metro CH32V407/467, Adafruit Jaywalk |

The Metro CH32V407/467 ship with TinyUF2 installed. See the [Metro board guide](variants/CH32V4x7/ADAFRUIT_METRO/README.md#tinyuf2) to install or recover it, and the [UF2 notes](tools/uf2/README.md) for more on UF2 uploads.

### Beta: latest `main`

To try changes before they're released, add this URL as well:

```
https://raw.githubusercontent.com/ch32-community/board_manager_files/refs/heads/temp-dev/package_ch32-community_dev_index.json
```

Then install **CH32 Community Core (BETA)** from the Boards Manager. It installs alongside the regular core. A new build is published automatically each time a pull request is merged into `main`, versioned `YYMMDD-dev-build.PR.N` (for example `261215-dev-build.PR.214` is the build from merging pull request #214). The builds from the last 10 merges stay available, so you can go back if one breaks something. These builds aren't tested on hardware, so use the regular core for anything important.

**Adafruit Jaywalk (CH32V203G6)** uses the 96 MHz internal clock and USB device
peripheral. Select **Adafruit Jaywalk**, double-click RESET to mount **DAPBOOT**,
then select that drive and upload with **TinyUF2 (USB drive)**. This requires the
[16 KiB TinyUF2 bootloader](https://github.com/adafruit/tinyuf2/blob/master/ports/ch32v20x/boards/adafruit_ch32v203_dap/README.md#initial-installation-and-recovery),
which starts the application at `0x4000`. **WCH-ISP** and **WCH-SWD** build
a factory image starting at address zero and can overwrite the bootloader.

### Quick test

```cpp
void setup() {
  pinMode(LED_BUILTIN, OUTPUT);
}

void loop() {
  digitalWrite(LED_BUILTIN, HIGH);
  delay(500);
  digitalWrite(LED_BUILTIN, LOW);
  delay(500);
}
```

If your board variant doesn't define `LED_BUILTIN`, substitute a GPIO pin that has an LED attached.

## 🧩 Supported boards

| Family | Tested Board | ADC | DAC | USART | GPIO | EXTI |SysTick | SPI (Master) | SPI (Slave) | I2C (Master) | I2C (Slave) |
| :-- | :-- | :-: | :-: | :-: | :-: | :-: | :-: | :-: | :-: | :-: | :-: |
| CH32V00x | CH32V003F4P        | ✅ | ❌ | ✅ | ✅ | ✅ | ✅ | ✅ | | ✅ | ✅ |
| CH32VM00X | CH32V006K8        | ✅ | ❌ | ✅ | ✅ | ✅ | ✅ | ✅ | | ✅ | |
| CH32V10x | CH32V103R8T6_BLACK | ✅ | ❌ | ✅ | ✅ | ✅ | ✅ | ✅ | | ✅ | |
| CH32V20x | CH32V203G8U        | ✅ | ❌ | ✅ | ✅ | ✅ | ✅ | ✅ | | ✅ | |
| CH32V30x | CH32V307VCT6_BLACK | ✅ | ✅ | ✅ | ✅ | ✅ | ✅ | ✅ | | ✅ | |
| CH32V4x7 | Adafruit Metro CH32V467 | ✅ | ✅ | ✅ | ✅ | | ✅ | ✅ | | 🟡¹ | ✅² |
| CH32X035 | CH32X035G8U        | ✅ | ❌ | ✅ | ✅ | ✅ | ✅ | ✅ | | ✅ | |
| CH32L10x | CH32L103C8T6       |    | ❌ |    |    |    |    |    | |    | |


| Family | Board |
| :-: | :-- |
| ✅ | Supported|
| 🟡 | Partial support |
| ❌ | Not supported by hardware|
| \[empty\] | Unknown |

¹ `Wire` uses the I3C controller in legacy I2C mode: controller only, 400 kHz, and only with **Clock select → 100 MHz**. See the [Metro board guide](variants/CH32V4x7/ADAFRUIT_METRO/README.md) for its limits.
² Peripheral (target) mode is on `Wire1`, pins D3/SDA and D2/SCL.

### Chips and boards you can select

| Tools → Board | Tools → Board select |
| :-- | :-- |
| CH32V003 | CH32V003F4 (TSSOP20), A4 (SOP16), J4 (SOP8). [Pinouts](variants/CH32V00x/README.md) |
| CH32V00x/M00x | CH32V002F4, A4, D4, J4 · CH32V006K8, F8, E8 · CH32M007E8. [Pinouts](variants/CH32VM00X/README.md) |
| CH32X035/X033 | CH32X035G8U · [CH32X033F8P](variants/CH32X035/CH32X033F8P/README.md) |
| CH32V10x | CH32V103R8T6 |
| CH32V20x | CH32V203RB, C8, C6, G8, G6 · CH32V208WB · Adafruit QTPy CH32V203G6 · LANA TNY CH32V203G6 |
| CH32V30x | CH32V307VCT6 |
| CH32L10x | CH32L103C8T6 |
| CH32V4x7 | Adafruit Metro CH32V407 · Adafruit Metro CH32V467. [Board guide](variants/CH32V4x7/ADAFRUIT_METRO/README.md) |
| Adafruit Jaywalk | CH32V203G6 with the 16 KiB TinyUF2 bootloader (see [Upload methods](#upload-methods)) |

Missing your chip? [Open an issue](https://github.com/ch32-community/arduino_core_ch32/issues/new) or send a pull request. New variants are very welcome.

## ⚙️ Board options

### Hardware compatibility

**Tools > Hardware compatibility** chooses how the `HardwareTimer` library talks to the timer hardware.

| Setting | What it does |
| :-- | :-- |
| **Disabled (default)** | Uses smaller, faster code that writes the timer registers directly. It relies on the register layout of the supported CH32 chips. |
| **Enabled** | Defines `ENSURE_COMPATIBILITY` and uses WCH's standard peripheral library functions (`TIM_ICInit`, `TIM_OCxPreloadConfig`, and so on). Expect a few hundred bytes more flash. |

Leave it on **Disabled** unless you run into one of these:

- Timer features (PWM, input capture, frequency measurement) behave differently than expected, and you want to rule out the direct-register code.
- You are porting the core to a new chip whose timer registers differ from the supported ones. A build stopping with a `static_assert` error that mentions `ENSURE_COMPATIBILITY` means the direct-register code doesn't match that chip.

Both settings use the same `HardwareTimer` API, so your sketch doesn't change.

With Arduino CLI, add the option to the FQBN, for example `--fqbn ch32-community:ch32v:CH32V20x_EVT:compatibility=enabled`. With other build systems, add `-DENSURE_COMPATIBILITY` to the compiler flags.

## 🖥️ Platform setup

**WCH-SWD** uploads go through a **WCH-LinkE** programmer using the OpenOCD and toolchain builds from [MounRiver Studio (MRS)](http://www.mounriver.com/). See [Upload methods](#upload-methods) for the USB-only options.

<details>
<summary><b>Windows</b></summary>

If uploads fail, make sure your WCH-LinkE firmware matches the latest version shipped with MRS. Firmware and tooling details are in [WCH's WCH-Link repository](https://github.com/openwch/ch32v307/tree/main/WCH-Link).

</details>

<details>
<summary><b>Linux</b></summary>

After installing the board package for the first time, run the setup script once so the udev rules and libraries get installed:

```bash
cd ~/.arduino15/packages/ch32-community/tools/beforeinstall/1.0.0
./start.sh
```

You'll be asked for your sudo password. The script copies the required libraries, registers them, installs the udev rules and reloads them. Expect output similar to:

```text
Copy Libs
Register new Libs
copy rules
Reload rules
DONE
```

Boards that upload with **TinyUF2** (Adafruit Metro CH32V407/467 and Jaywalk) also need Python 3. On Linux the core uses your system's `python3`, so install it with your distribution's package manager if it's missing (for example `sudo apt install python3`). No extra Python packages are needed. On Windows and macOS, Boards Manager installs its own Python. Without Python 3 the build stops after linking with `exec: "python": executable file not found`. See [the UF2 notes](tools/uf2/README.md#python-dependency) for details.

</details>

<details>
<summary><b>macOS</b></summary>

Install `libusb` before your first upload:

```bash
brew install libusb
```

If you still see libusb errors on upload, please [open an issue](https://github.com/ch32-community/arduino_core_ch32/issues/new) with your macOS version and the full error output.

</details>

## 🤝 Contributing

This is a volunteer project and help is appreciated, whether that's testing on real hardware, fixing a peripheral driver, adding a variant or improving the docs.

- **Found a bug?** [Open an issue](https://github.com/ch32-community/arduino_core_ch32/issues/new) with your board, core version, Arduino IDE version, OS and a minimal sketch that reproduces it.
- **Fixed something or added a board?** [Send a pull request](https://github.com/ch32-community/arduino_core_ch32/pulls). Small, focused PRs are easiest to review.
- **Have an idea or question?** Start a thread in [Discussions](https://github.com/ch32-community/arduino_core_ch32/discussions).

## 💬 Getting help

Please use [GitHub Issues](https://github.com/ch32-community/arduino_core_ch32/issues) for bugs and [Discussions](https://github.com/ch32-community/arduino_core_ch32/discussions) for questions. Issues with the MRS toolchain on macOS can also be directed to the MRS team at <support@mounriver.com>.

## 🙏 Credits

- **WCH**, for the original [Arduino core](https://github.com/openwch/arduino_core_ch32), the CH32 SDK and the chips themselves.
- **The MounRiver Studio team**, for the toolchain and OpenOCD work this core builds on.
- Everyone who has [contributed](https://github.com/ch32-community/arduino_core_ch32/graphs/contributors) fixes, boards and bug reports.

*This is an independent community project and is not affiliated with or endorsed by WCH.*
