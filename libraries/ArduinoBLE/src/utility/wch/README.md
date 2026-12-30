# ArduinoBLE on the CH32V208 (WCH's BLE stack)

This library is Arduino's [ArduinoBLE](https://github.com/arduino-libraries/ArduinoBLE)
2.1.1, unchanged, except for its host layer. Upstream's `utility/HCI.cpp`,
`utility/ATT.cpp` and `utility/L2CAPSignaling.cpp` talk HCI to a separate
Bluetooth controller. The CH32V208 has no HCI controller: its radio is driven by
WCH's BLE stack (`libwchble.a`, V1.4). The files in this folder implement the
same classes (`HCIClass`, `ATTClass`, `L2CAPSignalingClass`) on top of that stack.
Everything else (`BLEDevice`, `BLECharacteristic`, `GAP`, `GATT`, ...) is upstream's
code.

Left out, because this core doesn't use it:
- `extras/` (unit tests), `docs/`, `.github/`, `.codespellrc`, `.gitignore`, `CHANGELOG`
- the HCI transports of other boards: `src/utility/HCI?*Transport*` (not `HCITransport.h`)
  and `CordioHCICustomDriver.h`
- upstream's examples (`examples/Central`, `examples/Peripheral`)

| File | Contents |
| --- | --- |
| `BLEChipWch.h` | the supported chips: defines `ARDUINOBLE_WCH` and the chip family |
| `BLEStackWch.h` | what the WCH files share, including the interface of the chip files |
| `BLEStackWch.cpp` | stack setup, TMOS task, bond manager, the core's hooks |
| `BLEChipWch_V20x.cpp` | the CH32V208: crystal clock check, radio interrupts, bond storage in flash, RTC timebase, calibration, transmit power levels, entropy |
| `HCI_WCH.cpp` | `HCIClass`: advertising, scanning, connections (WCH's GAP roles) |
| `ATT_WCH.cpp` | `ATTClass`: GATT server tables, GATT client procedures, notifications |
| `L2CAPSignaling_WCH.cpp` | `L2CAPSignalingClass`: connection parameters, pairable state |
| `BLERandom.cpp` | random numbers for the stack and the passkeys (its own generator is predictable) |
| `BLESecureConnections.cpp`, `micro-ecc/` | P-256 and AES-CMAC for LE Secure Connections |
| `BLEWch.h`, `BLEWch.cpp` | extras beyond ArduinoBLE's API (`BLEWch`) |
| `BLEWch5.cpp` | `BLEWch`'s BLE 5 functions (linked only when a sketch uses one) |
| `wchble.h` | WCH's stack header (CH32V208) |

## Requirements

- **The system clock must come from the 32 MHz crystal (HSE).** With the PLL on the
  internal oscillator, connections come up but no data gets through. The clock is
  not switched at run time, since that would pull it from under USB and the other
  peripherals. A sketch built with an internal clock stops with an `#error`:
  - Arduino IDE: *Tools > Clock select* > one of the *External* entries
    (e.g. *144MHz External*)
  - PlatformIO: `board_build.clock_source = hse+pll`
- The stack's link layer runs in the stack's task loop, not in interrupts. The core
  turns it in `loop()` (via `BLE.poll()`) and inside `delay()`. Code that blocks
  for long without `delay()` (busy loops, long blocking reads) drops connections
  once it exceeds the supervision timeout.
- The stack's timebase is the RTC: `BLE.begin()` sets up its counter (as WCH's own
  examples do), so the RTC can't serve as a clock in the sketch.
- `BLE` event handlers (connected, disconnected, discovered) run only from
  `BLE.poll()` (or the library's own waits), as upstream. Characteristic event
  handlers (read, written, subscribed, updated) run while the stack handles the
  request, since its answer depends on them: also inside `delay()`. They should be
  short; client calls that wait for an answer (reading or writing a remote
  characteristic, discovery) fail in them. A service added in one is registered
  with the stack right after the handler (in `BLE.poll()` or `delay()`);
  `BLE.advertise()` there starts advertising once it is.

## Differences from upstream

- **Pairing:** WCH's bond manager has no numeric comparison.
  - With `BLE.setDisplayCode()`: passkey pairing, where the CH32V208 shows the code
    and the peer enters it.
  - Without it: Just Works.
  - `BLE.setBinaryConfirmPairing()` is asked once per new pairing, before the code.
  - Entering a code shown by the peer is not supported: ArduinoBLE has no API
    for it.
  - LE Secure Connections are used when the peer supports them, else legacy pairing
    (`-DARDUINOBLE_NO_SECURE_CONNECTIONS`: legacy only).
- **Bonds** are stored by the stack in the flash (see `ARDUINOBLE_SNV_ADDR`). The
  key-storage callbacks (`BLE.setStoreLTK()`, `setGetLTK()`, `setStoreIRK()`,
  `setGetIRKs()`) are accepted but not called. `BLEWch.deleteAllBonds()` deletes the bonds.
  When a peripheral has lost its bond, a new pairing follows if `BLE.setPairable()` allows it.
- **Connections:** two at a time.
- **HCI level:** `HCI.debug()` and the raw HCI methods have no effect: there are no
  HCI packets.

## Extras (`#include <utility/wch/BLEWch.h>`)

The `BLEWch` object. Its names follow arduino-esp32's BLE library where it has
the same function, so ESP32 sketches port with few changes:

| `BLEWch.` | Meaning | arduino-esp32 |
| --- | --- | --- |
| `isInitialized()` | true between `BLE.begin()` and `BLE.end()` | `BLE.isInitialized()` |
| `setPower(dBm)`, `getPower()` | transmit power, the chip's next lower level (CH32V208: 7 to -18 dBm), default 0 dBm; also before `BLE.begin()` | `BLE.setPower()`, `BLE.getPower()` |
| `setStaticPassKey(passkey)` | passkey pairing with a fixed 6-digit passkey that the peer enters, also without `BLE.setDisplayCode()` | `BLESecurity::setStaticPassKey()` |
| `setRandomPassKey()`, `getPassKey()` | back to a random passkey per pairing; the fixed or the last passkey | `BLESecurity::setRandomPassKey()`, `getPassKey()` |
| `deleteAllBonds()` | deletes all bonds from the flash | `BLESecurity::deleteAllBonds()` |
| `getMTU(device)` | ATT MTU of a connection: notifications and writes carry up to MTU - 3 bytes | `BLEConnInfo::getMTU()` |
| `getMinMTU()` | the smallest ATT MTU of all connections | |

### BLE 5: extended and periodic advertising

Also with arduino-esp32's names (`BLEAdvertising`, `BLEScan`, `BLEAdvertisedDevice`),
on the `BLEWch` object. WCH's stack has one advertising set: `instance` is 0. The
examples in `examples/WCH` are arduino-esp32's BLE 5 examples, ported.

| `BLEWch.` | Meaning |
| --- | --- |
| `setExtType(0, type)` | `BLEAdvType::ConnectableScannable` (connectable; extended advertising can't be both), `ScannableUndirected`, `NonConnectable` (needed for periodic advertising) |
| `setExtPhy(0, primary, secondary)` | `BLEPhy::PHY_1M`, `PHY_Coded` (primary), also `PHY_2M` (secondary) |
| `setExtInterval(0, min, max)`, `setExtSID(0, sid)` | interval in 0.625 ms units; advertising set ID |
| `setExtAdvertisementData(0, data)`, `setExtScanResponseData(0, data)` | a `BLEAdvertisingData`, or raw bytes up to 460 |
| `startExtended(0, durationMs, maxEvents)`, `stopExtended(0)` | extended advertising replaces `BLE.advertise()`; 0 = no limit |
| `setPeriodicAdvInterval(0, min, max)`, `setPeriodicAdvTxPower(0, on)`, `setPeriodicAdvData(0, data)` | interval in 1.25 ms units; data also while it runs |
| `startPeriodicAdv(0)`, `stopPeriodicAdv(0)` | after `startExtended()`, with `NonConnectable` |
| `onExtendedScanResult(handler)` | called from `BLE.poll()` with a `BLEWchAdvertisedDevice`: `getAddress()`, `getName()`, `getRSSI()`, `getPrimaryPhy()`, `getSecondaryPhy()`, `getAdvSID()` (0xFF: legacy), `getPeriodicInterval()`, `isLegacyAdvertisement()`, `isConnectable()`, `getPayload()`, `getDataStatus()` (0: complete, 1: more reports follow, 2: truncated) ... |
| `startExtendedScan(durationMs, scan1M, scanCoded, active)`, `stopExtendedScan()`, `isExtendedScanning()` | extended and legacy advertising; 0 = until stopped. `BLE.scan()` keeps working alongside |
| `createPeriodicSync(device, skip, timeoutMs)`, `createPeriodicSync(address, sid, ...)` | sync to a periodic advertiser; scans by itself until the sync is established |
| `onPeriodicSync(handler)`, `onPeriodicReport(handler)`, `onPeriodicLost(handler)` | sync established (handle, SID, address, PHY, interval), data (handle, RSSI, TX power, data, length; `BLEWch.periodicReportDataStatus()` in the handler: as `getDataStatus()`), sync lost. `BLE.end()` terminates the sync |
| `cancelPeriodicSyncCreate()`, `terminatePeriodicSync(handle)` | |

ArduinoBLE's own scan (`BLE.scan()`, `BLE.available()`) also lists extended
advertisers whose data fits a legacy report (31 bytes), so `connect()` works with
`BLEWch` extended advertising too.

## Another chip with WCH's BLE stack

The files above `BLEChipWch_*.cpp` only use the stack's API (GAP roles, GATT,
bond manager, TMOS), which WCH's BLE libraries share (checked against
LIBCH58xBLE V2.1 for the CH58x). A new chip family needs:

1. its macro, `ARDUINOBLE_WCH` and `ARDUINOBLE_WCH_BLE5_QUEUE` in `BLEChipWch.h`
2. the stack's header from WCH's EVT (`EXAM/BLE/LIB`), included in `BLEStackWch.h`
3. the stack library as `src/<build.mcu>/libwchble.a` (`precompiled=true` takes
   the folder of the chip's core; chips with different stack libraries need
   different folders), and the folder in `link_ble_lib.py` (PlatformIO)
4. `BLEChipWch_<family>.cpp`: the functions under "BLEChipWch_<family>.cpp" in
   `BLEStackWch.h`, from the HAL of WCH's EVT (`EXAM/BLE/HAL`)

The fields of the stack's configuration differ between the libraries (for
example the timing clock: `ClockFrequency`/`ClockAccuracy` on the CH32V208,
`SelRTCClock` on the CH58x): `bleChipConfigure()` fills in the chip's fields,
`BLEStackWch.cpp` the others.

## Configuration (`-D` build flags)

| Macro | Default | Meaning |
| --- | --- | --- |
| `ARDUINOBLE_MEMHEAP_SIZE` | 8192 | heap of the stack in bytes |
| `ARDUINOBLE_BUFF_MAX_LEN` | 251 | link layer packet length (ATT MTU = this - 4), 70 to 251; 27 to 251 with `ARDUINOBLE_NO_SECURE_CONNECTIONS` |
| `ARDUINOBLE_BUFF_NUM` | 5 | link layer buffers |
| `ARDUINOBLE_TX_NUM_EVENT` | 1 | packets per connection event |
| `ARDUINOBLE_SNV_ADDR` | `0x08077800` | CH32V208: bond storage, behind the 448 KB the linker uses for code |
| `ARDUINOBLE_SNV_NUM` | 3 | CH32V208: 512-byte blocks of bond storage (one per bond) |
| `ARDUINOBLE_LSE` | off | CH32V208: sleep clock from a 32.768 kHz crystal instead of the LSI |
| `ARDUINOBLE_NO_SECURE_CONNECTIONS` | off | legacy pairing only |
| `ARDUINOBLE_BLE5_QUEUE` | 4 (CH32V208) | `BLEWch` BLE 5 reports waiting for `BLE.poll()` (about 270 bytes of heap each); more are dropped |

## Updating

**Upstream ArduinoBLE.** Copy a release over this library, except:
- `library.properties`, plus `library.json` and `link_ble_lib.py` (PlatformIO),
  which aren't in upstream
- `src/QingKe-V4C/`
- `src/utility/wch/`
- `examples/WCH/`

Then delete upstream's `src/utility/HCI.cpp`, `src/utility/ATT.cpp` and
`src/utility/L2CAPSignaling.cpp`, and what is left out (see the top). To check that all
other files are upstream's:

    diff -r --strip-trailing-cr --exclude=wch --exclude=WCH --exclude=QingKe-V4C \
        --exclude=library.properties --exclude=library.json --exclude=link_ble_lib.py \
        --exclude=extras --exclude=docs --exclude=.github --exclude=.codespellrc \
        --exclude=.gitignore --exclude=CHANGELOG --exclude='HCI?*Transport*' \
        --exclude='CordioHCI*' --exclude=Central --exclude=Peripheral \
        ArduinoBLE-2.1.1 libraries/ArduinoBLE

It lists only the three deleted files.

(`--strip-trailing-cr`: git may check the files out with CRLF line endings on Windows.)

**`libwchble.a`** is WCH's library from the BLE `LIB` folder of WCH's CH32V20x
EVT, with one change. The symbol `const_Rb` (AES-CMAC
constant of `sm_toolbox.o`) is made local, because upstream's `utility/btct.cpp`
defines a global `const_Rb` too:

    riscv32-wch-elf-objcopy --localize-symbol=const_Rb libwchble.a

Only that symbol's binding changes (`R` to `r` in `nm`); the code is unchanged.
