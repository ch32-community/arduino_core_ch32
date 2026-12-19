# ArduinoBLE for the CH32V208

Bluetooth Low Energy for the CH32V208 with the API of the
[ArduinoBLE](https://github.com/arduino-libraries/ArduinoBLE) library, so that
ArduinoBLE sketches and tutorials work unchanged, as a peripheral and as a
central.

Underneath is WCH's BLE stack, `libwchble.a` V1.4 from WCH's EVT
(`EVT/EXAM/BLE/LIB` in [openwch/ch32v20x](https://github.com/openwch/ch32v20x)).
That stack is TI's BLE-Stack host (GAPRole, GATTServApp, TMOS) on WCH's link
layer, without an HCI transport, so ArduinoBLE's own host can't run on it. This
library implements the ArduinoBLE classes on WCH's GAPRole/GATTServApp API
instead. The integration (HAL, timebase, interrupts) follows WCH's EVT and
DeqingSun's CH573 port of the BLEPeripheral API.

## Supported

The peripheral role:

- `BLE`: `begin()`, `end()`, `poll()`, `poll(timeout)`, `connected()`,
  `disconnect()`, `address()`, `rssi()`, `central()`, `setLocalName()`,
  `setDeviceName()`, `setAppearance()`, `setAdvertisedService()`,
  `setAdvertisedServiceUuid()`, `setAdvertisedServiceData()`,
  `setManufacturerData()`, `setAdvertisingData()`, `setScanResponseData()`,
  `setAdvertisingInterval()`, `setConnectionInterval()`,
  `setSupervisionTimeout()`, `setConnectable()`, `addService()`, `advertise()`,
  `stopAdvertise()`, `setEventHandler()` (`BLEConnected`, `BLEDisconnected`,
  `BLEConnectionParamsUpdated`)
- `BLEService`, `BLECharacteristic`, `BLEDescriptor`, the typed
  characteristics (`BLEByteCharacteristic`, `BLEIntCharacteristic`, ...),
  `BLEStringCharacteristic`, `BLEAdvertisingData`
- read, write, write without response, long reads and writes, notify and
  indicate (`writeValue()` sends them to a subscribed central), `written()`,
  `subscribed()`, characteristic event handlers (`BLEWritten`, `BLERead`,
  `BLESubscribed`, `BLEUnsubscribed`)
- `BLEDevice` for the connected central: `address()`, `connected()`,
  `disconnect()`, `rssi()`
- CH32V208 specific: `BLE.setTxPower(dBm)` (-18 to +7 dBm)

The central role:

- scanning: `BLE.scan()`, `scanForName()`, `scanForUuid()`,
  `scanForAddress()` (each with or without duplicates), `stopScan()`,
  `available()`, the `BLEDiscovered` event
- `BLEDevice` of a scanned peripheral: `address()`, `rssi()`, `localName()`,
  `hasLocalName()`, `advertisedServiceUuid()`, `advertisedServiceUuidCount()`,
  `hasAdvertisedServiceUuid()`, `advertisementData()`, `manufacturerData()`,
  `connect()`, `discoverAttributes()`, `discoverService()`, `deviceName()`,
  `appearance()`, `service()`, `characteristic()`, `rssi()`, `disconnect()`
- remote services, characteristics and descriptors: `read()`, `readValue()`,
  `writeValue()` (with and without response, long values with prepared
  writes), `subscribe()`/`unsubscribe()` for notifications and indications,
  `valueUpdated()`, the `BLEUpdated` event handler
- `BLE.setTimeout(ms)`: how long `connect()` and GATT requests wait (5 s)

Both roles work at the same time: one connection as a peripheral and one as a
central. Advertising stops while a central is connected and starts again
after it disconnects, as before.

Pairing and bonding, in both roles:

- `BLE.setPairable(YES/NO/ONCE)`, `pairable()`, `paired()`
- characteristics that need an encrypted connection: `BLEEncryption`, or
  `BLEAuthentication` for a passkey-paired one, added to the properties
  (also for subscribing)
- Just Works, or passkey entry with `BLE.setDisplayCode()`: this side shows the
  code, the other side enters it
- `BLE.setBinaryConfirmPairing()`: called to accept each pairing (there's no
  code to compare: WCH's stack has no numeric comparison)
- bonds are kept in flash: bonded devices encrypt again without pairing, also
  after a reset. `BLE.clearBonds()` (CH32V208 specific) forgets them.
- as a central, a read, write or subscribe that the peripheral refuses with
  "insufficient authentication/encryption" pairs (or encrypts with the bond)
  and is sent again
- `setStoreIRK()`, `setGetIRKs()`, `setStoreLTK()`, `setGetLTK()` are accepted
  but not called: WCH's stack stores the keys itself

Pairing uses LE Secure Connections when the peer offers it too, else LE legacy
pairing; peers that accept only Secure Connections pair as well. WCH's stack
implements the protocol and leaves the cryptography to the application
(`BLESecureConnections.cpp`):

- P-256 key exchange: [micro-ecc](https://github.com/kmackay/micro-ecc) v1.1
  (`src/utility/micro-ecc`), about 150 ms per key pair and per DH key, i.e.
  about 0.3 s more per pairing; it checks the peer's public key (invalid curve
  attack)
- AES-CMAC (f4, f5, f6, g2): on the radio's AES block (`LL_Encrypt()`)

Random numbers (`BLERandom.cpp`): the stack's own generator, `tmos_rand()`, is
a linear congruential generator that starts from a constant and adds the RTC
counter. Its pairing code uses the low 16 bits, which form a generator of their
own: one nonce seen on the air gives away the next ones, and with them the
passkey of Secure Connections passkey entry (shown on a CH32V208W: the passkey
recovered from a capture, each bit before the V208 revealed its nonce). The library therefore feeds the stack from its own
generator, through `srandCB`, which makes every `tmos_rand()` output random:
the jitter of the LSI against the system clock (LSI calibration counter),
condensed and expanded with ChaCha20. Private keys and passkeys take fresh
samples each time. The chip's RNG described in the reference manual doesn't
respond on a CH32V208W (its clock enable can't be set).

LE legacy pairing stays as weak as it is everywhere: an eavesdropper of the
pairing finds its key by trying all passkeys.

WCH's bond manager (V1.4) stores a Secure Connections key only for the
peripheral role; the library copies it for the central role, so a central
encrypts again with the bond. `-DARDUINOBLE_NO_SECURE_CONNECTIONS` leaves Secure
Connections out (about 5 KB less flash).

Not supported (yet): more than one connection per role, numeric comparison,
entering a passkey, `BLEAuthorization`, `broadcast()`.

## How it runs

The stack runs in `BLE.poll()`. The core calls it after every `loop()`, and
`BLE.central()` and `BLEDevice::connected()` call it too, like in ArduinoBLE.
Event handlers run from there. The radio itself is interrupt driven, so a
`delay()` in `loop()` keeps the connection, but GATT requests wait until the next
poll.

## Resources

- **Flash:** the stack is about 145 KB, the central role adds about 38 KB,
  LE Secure Connections about 5 KB, the random number generator about 1 KB. The CH32V208WB board therefore offers 448 KB
  of flash, like WCH's BLE projects. Code beyond the first 128 KB runs from the
  slower part of the flash. Time-critical code of the stack (`.highcode`) is
  placed first.
- **RAM:** about 13 KB, 8 KB of which is the stack's heap.
- **Time:** `BLE.begin()` collects entropy for about 40 ms; a pairing with
  Secure Connections takes about 0.3 s more than legacy pairing.
- **Bonding data:** 768 bytes of flash at `0x08077C00` (behind the 448 KB). The
  stack writes it with interrupts off for a few milliseconds per 256 byte page,
  from the zero-wait flash: while the flash is unlocked for writing, code in
  the rest of the flash can't run.
- **Clocks:** the radio needs the 32 MHz crystal (HSE). When the PLL runs from
  the HSI, `BLE.begin()` moves it to the HSE at the same frequency: with the PLL
  on the HSI, connections come up but no data gets through.
- **RTC:** the stack's timebase. It runs on the LSI (calibrated by the stack),
  or on a 32.768 kHz crystal with `-DARDUINOBLE_LSE`. Don't use the RTC for
  anything else.
- **ADC1:** the stack measures the internal temperature now and then, to
  recalibrate the radio. The ADC1 registers are saved and restored around it.
  The radio and LSI calibration itself runs every 2 minutes.
- **Interrupts:** `BB_IRQHandler`, `LLE_IRQHandler` and the ecall handlers.

## Configuration

Build flags (`-D...`) for special cases:

| Flag | Default | |
|---|---|---|
| `ARDUINOBLE_MEMHEAP_SIZE` | 8192 | heap of the stack |
| `ARDUINOBLE_BUFF_MAX_LEN` | 251 | link layer packet length; the largest ATT MTU is this minus 4 |
| `ARDUINOBLE_BUFF_NUM` | 5 | packet buffers |
| `ARDUINOBLE_SNV_ADDR` | `0x08077C00` | bonding data in flash |
| `ARDUINOBLE_SNV_NUM` | 3 | 256 byte blocks of bonding data |
| `ARDUINOBLE_LSE` | not set | use a 32.768 kHz crystal instead of the LSI |
| `ARDUINOBLE_SCAN_DEVICES` | 128 | devices a scan without duplicates remembers |
| `ARDUINOBLE_NO_SECURE_CONNECTIONS` | not set | legacy pairing only |

## PlatformIO

The library comes with the core. Platform versions that still give the V208 only
the zero-wait flash as program size need, in `platformio.ini`:

```ini
board_upload.maximum_size = 458752
board_upload.set_memory_split = no
```

## Licence

The library's own code: LGPL 2.1 or later, like ArduinoBLE. `libwchble.a` and
`wch/wchble.h` are WCH's, from their EVT, unchanged; WCH allows their use with
WCH microcontrollers. micro-ecc (`src/utility/micro-ecc`): BSD 2-clause, see its
LICENSE.txt and README.md.
