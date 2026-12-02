## **EEPROM Library** for Arduino CH32

### **What is the EEPROM library**

The EEPROM library provides an easy to use interface to interact with the internal non-volatile storage found in Arduino boards. 
This CH32 version of the library provides a familiar API to emulated EEPROM, using the option bytes area in flash memory or the end of code flash, depending on the chip. See [Supported chips](#supported-chips) for what works where.

Ported to CH32 by Maxint R&D, based on multiple sources:
- Code from the Option Data example of CH32V003fun by @CNLOHR and various WCH EVT Flash examples.
- Arduino original copyright (c) 2006 David A. Mellis.  All right reserved. New version by Christopher Andrews 2015.
- ESP8266 version copyright (c) 2014 Ivan Grokhotkov. All rights reserved.

## Table of contents
- [Supported chips](#supported-chips)
- [CH32V003 emulated EEPROM](#ch32v003-emulated-eeprom)
- [CH32 boards with larger emulated EEPROM](#ch32-boards-with-larger-emulated-eeprom)
- [Emulated EEPROM in code flash](#emulated-eeprom-in-code-flash)
- [Choosing where EEPROM is stored](#choosing-where-eeprom-is-stored)
- [How to use this library](#how-to-use-this-library)
- [Library functions](#library-functions)
- [Features & limitations](#features--limitations)
- [Disclaimer](#disclaimer)

### Supported chips
The library compiles for every series in this core, but writing only works where the write method matches the chip.

| Series | Global `EEPROM` uses | Size | Status |
|---|---|---|---|
| CH32V00x (V003) | Option bytes | 26 B | Tested with earlier versions of the library; not yet run with `eeprom_selftest` |
| CH32VM00X (V002/V004/V006/V007) | Option bytes | 122 B | Tested on V006 (`eeprom_selftest`: option bytes, reset). Earlier library versions were also tried on V002, but their write method failed intermittently |
| CH32X035 (X033/X035) | Option bytes | 122 B | Earlier write method tested on X033; the current method (same as VM00X) not yet tested |
| CH32V20x (V203) | Code flash | 1 KB | Tested on V203 (`eeprom_selftest`): code flash and option bytes at 120 and 144 MHz, reset |
| CH32V30x (V307) | Code flash | 1 KB | Tested on V307 (`eeprom_selftest`): code flash at 96 and 144 MHz, option bytes at 144 MHz, reset and power cycle |
| CH32V10x (V103) | Code flash | 1 KB | Tested on V103 at 72 MHz (`eeprom_selftest`: code flash, option bytes refuse to write, reset) |
| CH32L10x (L103) | Code flash | 1 KB | Not yet tested on hardware |
| CH32V4x7 (V407/V467) | Code flash | 1 KB | Not yet tested on hardware |

The option bytes can also be used on CH32V20x/V30x (58 B, tested on CH32V203 and CH32V307) and CH32V4x7 (26 B, not yet tested) with `EEPROMStore<EEPROM_OptionBytes>`;
see [Choosing where EEPROM is stored](#choosing-where-eeprom-is-stored). On these chips each byte is written with its
inverse, as the WCH SDK does, and every `commit()` erases and rewrites the whole area: about 150 ms on a CH32V307
(17 ms erase plus 2 ms per byte). An erased option byte reads 0xE339 on the CH32V307 rather than 0xFFFF; the library
reports it as 0xFF. The option bytes are **disabled** on CH32V10x (the chip
needs a different, undocumented write sequence) and CH32L10x (it only programs option bytes in fast page mode).

Where the option bytes are disabled, `begin()` of an `EEPROMStore<EEPROM_OptionBytes>` leaves `length()` at 0, `read()` returns 0 and `commit()` returns `false`.
The flash is never written, so the chip's read protection and configuration bytes cannot be damaged. Sketches can check
`#if defined(EEPROM_HAS_OPTION_BYTES)` and `#if defined(EEPROM_HAS_CODE_FLASH)` to see what the chip supports.

Writing the option bytes also rewrites the chip's read protection, write protection and user configuration bytes. On a chip
marked *not yet tested*, keep a WCH-Link at hand: if those bytes are corrupted, the chip may need to be unprotected
with the WCH-Link, which erases its flash.

### CH32V003 emulated EEPROM 
On the CH32V003 there are 2+24 bytes available. The first two bytes are Option bytes data0 and data1.
All bytes are copied to a 26-byte long byte array in RAM. After changing a value the commit() method is used to write flash.

From the CH32V003 Data Sheet:
>  "Built-in 1920 bytes of system storage (System FLASH) for system bootloader storage (factory-cured
  bootloader) 64 bytes are used for the system non-volatile configuration information storage area and 64 bytes
  are used for the user select word storage area."

So next to 16kB of Code FLASH, the chip features 2kB Flash for boot, configuration and storage. That 64 bytes
user select word storage area is the area we can use to emulate on chip EEPROM memory.

From the CH32V003 Reference Manual:
>  "The user-option bytes is solidified in FLASH and will be reloaded into the corresponding register after system
  reset, and can be erased and programmed by the user at will. The user option bytes information block has a
  total of 8 bytes (4 bytes for write protection, 1 byte for read protection, 1 byte for configuration options, and
  2 bytes for storing user data), and each bit has its inverse code bit for checksum during loading."

These 8 bytes and their inverse use 16 bytes of flash. The total storage area page is 64 bytes, leaving 48 bytes available, 
(including required inverse values). This gives 24 bytes that can be used plus the two data0 and data1 bytes. 
Layout for uint8_t _data[26]: { ob[4], ob[6], ob[16...62] ].

The first release of this library was made for the CH32V003 and only uses the user select word storage area. 
It was tested using Arduino IDE 2.3.2 and OpenWCH core 1.0.4. 

### CH32 boards with larger emulated EEPROM 
Depending on the board, the size of the user-defined information storage area can be different, allowing for a larger emulated EEPROM. 
For all CH32 chips the starting address is 0x1FFFF800. The first 16 bytes is for configuration, including 4 bytes for data0/data1. 
The remainder can be used for EEPROM values and their inverse. The method to write these bytes can be different per chip. 
 -    64B  => 2+(64-16)/2=2+24=26B:    CH32V003
 -   128B => 2+(128-16)/2=2+56=58B:   CH32V103, CH32V20x, CH32V30x/31x
 -   256B => 2+(256-16)/2=2+120=122B: CH32V002/V004/V006/V007, CH32X033/X035
 
Currently tested to work: CH32V003/CH32V002/CH32V006/CH32X033.
(CH32VM00X required updated ch32v00x_flash.c from latest EVT code)
Future releases of this library may support other CH32 processors and allow for larger memory sizes.

### Emulated EEPROM in code flash
On all series except CH32V00x, CH32VM00X and CH32X035, the global `EEPROM` object does not use the option bytes. Instead
it keeps 1024 bytes of EEPROM in the last 1 KB of code flash, as set by the board's flash size (`upload.maximum_size`).
This is the same approach as upstream openwch/arduino_core_ch32.

| Series | Erase page | Write method |
|---|---|---|
| CH32V20x, CH32V30x | 256 B | Fast page erase and program |
| CH32L10x | 256 B | Fast page erase, page buffer loaded a word at a time |
| CH32V10x | 1 KB | Standard page erase, half-word programming |
| CH32V4x7 | 4 KB | Standard page erase, half-word programming. The 1 KB EEPROM is the top of the last 4 KB page, and `commit()` erases that whole page |

 - `EEPROM.length()` returns 1024.
 - The whole buffer is held in RAM (statically, no heap), so the global `EEPROM` object uses 1 KB of SRAM when the sketch uses it.
 - `commit()` only erases and rewrites the erase pages whose data changed, and verifies the result. It returns `false` on failure.
 - If the sketch is so large that it reaches into the erase page(s) of the EEPROM, `begin()` leaves `length()` at 0 and `commit()` returns `false`.
 - Writing flash takes time: on a CH32V307 each changed 256-byte page takes about 18 ms, so a full 1 KB `commit()` takes about 75 ms.
   Only pages that changed are written.
 - On CH32V20x/V30x running above 120 MHz (e.g. 144 MHz), HCLK is halved while the flash is written, as the reference manual requires,
   and interrupts are disabled for one page at a time (about 18 ms). `millis()` and `micros()` fall behind by the time spent
   writing, and serial data received during that time is lost.
 - On the CH32V4x7 boards the sketch starts at 0x8000, above the bootloader; the EEPROM is at the end of the flash after it.
   (Upstream ignores this offset and puts it 32 KB lower, so data is not shared with an upstream build on these boards.)
 - Uploading a new sketch keeps the EEPROM data only if the uploader does not erase the whole chip.

### Choosing where EEPROM is stored
The global `EEPROM` object uses the default storage of the chip. A sketch can also declare its own EEPROM objects
with a storage *backend* of its choice. The backend is a template parameter, so the choice is made when the sketch
is compiled and only the code of the backends that are used ends up in flash.

```cpp
#include <EEPROM.h>

EEPROMStore<EEPROM_OptionBytes> settings;              // option bytes, not on CH32V10x/L10x
EEPROMStore<EEPROM_CodeFlash<2048, 4096>> logbook;     // 2 KB, 4 KB below the end of code flash

void setup() {
  settings.begin();
  logbook.begin();
  settings.write(2, 42);
  settings.commit();
}
```

Each object has the same functions as `EEPROM` (`begin()`, `read()`, `write()`, `get()`, `put()`, `commit()`, ...).

| Backend | Chips | Size | Notes |
|---|---|---|---|
| `EEPROM_OptionBytes` | all except V10x, L10x | 26 B (V003, V4x7), 58 B (V20x/V30x), 122 B (VM00X, X035) | Survives uploading a new sketch. Every `commit()` also rewrites the chip's read protection, write protection and user configuration bytes; losing power during a commit could leave the chip read-protected or misconfigured. Tested on V203 and V307; **not yet tested on V4x7 hardware.** |
| `EEPROM_CodeFlash<Size, OffsetFromEnd>` | all except V00x, VM00X, X035 | `Size` bytes (multiple of 256, default 1024) | Stored `OffsetFromEnd` bytes below the end of code flash (default 0). `OffsetFromEnd` must be a multiple of the chip's erase page: 256 B, 1 KB on V10x, 4 KB on V4x7. Only changed erase pages are rewritten. Kept across uploads only if the uploader does not erase the whole chip. |

Things to keep in mind:
 - Each object holds a RAM copy of its storage. An object that the sketch never uses, including the global `EEPROM`, takes no RAM.
 - Two objects with the same backend share the same storage and overwrite each other's data. Give code flash areas different `OffsetFromEnd` values so they do not overlap. An area takes up whole erase pages, so areas must not share one: the global `EEPROM` (`EEPROM_CodeFlash<1024, 0>`) takes the last 1 KB, or the last 4 KB page on the V4x7. An offset of 4096 is clear of it on every chip.
 - Set the size and location with the template, not with a `#define` in the sketch: the library's `.cpp` file is compiled separately and would not see it.
 - `EEPROM_HAS_CODE_FLASH` is defined on chips that support `EEPROM_CodeFlash`, so a sketch can use `#if defined(EEPROM_HAS_CODE_FLASH)`.
 - `EEPROMClass` is the type of the global `EEPROM` object, so existing sketches that use it keep working.

See the [eeprom_backends example](examples/eeprom_backends/eeprom_backends.ino), which also serves as a hardware test.

### **How to use this library**
To use the library in your sketch you'll need to reference the library header file. You do this by adding an include directive to the top of your sketch. The library provides a global object variable named `EEPROM`. You use this object to access the library functions that are listed below.
This EEPROM library requires you to call EEPROM.begin() to initialize the object.

```Arduino
#include <EEPROM.h>

void setup(){
  EEPROM.begin();
}

void loop(){

}

```
You can find complete examples [here](examples/).

---


### **Library functions**

#### **`EEPROM.begin()`** 

This method initializes the EEPROM object. It reads the current data from permanent storage into a RAM memory buffer to allow speedy access. After writing data to memory, EEPROM.commit() needs to be called to save the data into permanent storage.

This method does not return any value.

#### **`EEPROM.erase()`** 

This method erases the RAM memory of the EEPROM object. Erased bytes have a default value of 255 (0xFF). After erasing the RAM memory, EEPROM.commit() needs to be called to erase the permanent storage.

This method does not return any value.

#### **`EEPROM.commit()`** [[_example_]](examples/eeprom_counter/eeprom_counter.ino)

The EEPROM object uses a RAM memory buffer to allow speedy access to its data. After writing data to memory, EEPROM.commit() needs to be called to save the data into permanent storage. 

This method returns `true` when the data was written and read back correctly, or when there was nothing to write. It returns `false` if writing failed or `begin()` could not open the storage.

#### **`EEPROM.length()`** [[_example_]](examples/eeprom_counter/eeprom_counter.ino)

This method returns an `size_t` containing the number of elements in the emulated EEPROM. On the CH32V003 there are 2+24 bytes available. _Future releases of this library may allow the begin() method to specify a larger size._

#### **`EEPROM.read( address )`** [[_example_]](examples/eeprom_read/eeprom_read.ino)

This method allows you to read a single byte of data from the EEPROM.
Its only parameter is an `int` which should be set to the address you wish to read.

The method returns the byte (`unsigned char` / `uint8_t`) containing the value read.

#### **`EEPROM.write( address, value )`** [[_example_]](examples/eeprom_write/eeprom_write.ino)
#### **`EEPROM.update( address, value )`** [[_example_]](examples/eeprom_write/eeprom_write.ino)

The `write()` method allows you to write a single byte of data to the EEPROM. The `update()` method is an alias of `write()`, added for compatibility reasons.
Two parameters are needed. The first is an `int` containing the address that is to be written, and the second is a the byte to be written (`unsigned char` / `uint8_t`). After writing data to memory, EEPROM.commit() needs to be called to save the data into permanent storage.

This method does not return any value.

#### **`EEPROM.get( address, variable )`** [[_example_]](examples/eeprom_get/eeprom_get.ino)

This method will retrieve any type of data from the EEPROM.
Two parameters are needed to call this method. The first is an `int` containing the address that is to be written, and the second is the variable you would like to read.

This method returns a reference to the `variable` passed in. It does not need to be used and is only returned for convenience.

#### **`EEPROM.put( address, variable )`** [[_example_]](examples/eeprom_put/eeprom_put.ino)

This method will write any type of data to the EEPROM.
Two parameters are needed to call this method. The first is an `int` containing the address that is to be written, and the second is the variable you would like to write. After writing data to memory, EEPROM.commit() needs to be called to save the data into permanent storage.

This method returns a reference to the `variable` passed in. It does not need to be used and is only returned for convenience.

#### **Subscript operator: `EEPROM[address]`** [[_example_]](examples/eeprom_crc/eeprom_crc.ino)

This operator allows using the `EEPROM` object like an array.  
EEPROM RAM elements can be read _and_ **_written_** directly using this method. After writing data to memory, EEPROM.commit() needs to be called to save the data into permanent storage.

This operator returns a reference to the EEPROM RAM elements.

```c++
uint8_t val;

//Read first EEPROM RAM element.
val = EEPROM[ 0 ];

//Write first EEPROM RAM element.
EEPROM[ 0 ] = val;

//Compare contents
if( val == EEPROM[ 0 ] ){
  //Do something...
}
```

#### **`EEPROM.ReadOptionBytes()`** [[_example_]](examples/eeprom_counter/eeprom_counter.ino)

This method is made available to show how the CH32 stores data in the user select word storage area.
The 8 words in the user option bytes information block are reloaded into their corresponding register after system reset.
For this reason the data0 and data1 bytes within that block can be read even before EEPROM.begin() is called.
After calling EEPROM.begin() these data0 and data1 bytes are copied into addresses 0 and 1 of the EEPROM RAM buffer.

The method returns a `uint32_t` value, containing the data0 and data1 bytes and their inversed values.

---

## Features & limitations
- The first release of this library was made for the CH32V003, offering 26 bytes of emulated EEPROM. It was tested on CH32V003 and CH32X033.
. The next release offered 122 bytes of emulated EEPROM on CH32X035/X033 and CH32VM00X (V002/V004/V006/V008). It passed tests on V002, V006 and X033.
- A test on V103 showed issues writing more than the first two bytes of the option bytes, so the option bytes are disabled on CH32V10x, and on CH32L10x, which uses another write method. These chips use code flash instead. See [Supported chips](#supported-chips) for which chips have been tested on hardware.
- Most CH32 EEPROM methods are the same as their equivalent on regular Arduino's. BEWARE: The begin() and end() methods are like their counterparts for ESP8266/ESP32, but are very different from the begin() and end() methods of EEPROM v2.0 by Christopher Andrews, who introduced them to support C++ iterators. This library follows the begin() convention introduced by the Serial and Wire classes, i.e. to initialize the object.

## Disclaimer
- All code on this GitHub account, including this library is provided to you on an as-is basis without guarantees and with all liability dismissed. It may be used at your own risk. Unfortunately I have no means to provide support.
