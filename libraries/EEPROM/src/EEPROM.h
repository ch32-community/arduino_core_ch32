/*
  EEPROM - Enables reading and writing to non-volatile storage in the processor.
  
  Emulates EEPROM in flash. The storage location is chosen by a backend:
   - EEPROM_OptionBytes: the user option bytes area (all chips except CH32V10x/L10x). On the CH32V003 there are 2+24 bytes
     available; the first two bytes are Option bytes data0 and data1.
   - EEPROM_CodeFlash<Size, OffsetFromEnd>: pages at the end of code flash (all but CH32V00x/VM00X/X035).
  All bytes are copied to a byte array in RAM. After changing a value the commit() method is used to write flash.
  The global EEPROM object uses the default backend of the chip; a sketch can declare its own
  EEPROMStore<Backend> objects to choose another location or size.

  Ported by Maxint R&D to CH32, based on multiple sources.
  Tested on CH32V003 using Arduino IDE 2.3.2 and OpenWCH core 1.0.4. 
  Includes code from Option Data example of CH32V003fun by CNLOHR.
  Arduino original copyright (c) 2006 David A. Mellis.  All right reserved.
  ESP8266 version copyright (c) 2014 Ivan Grokhotkov. All rights reserved.
  
  This library is free software; you can redistribute it and/or
  modify it under the terms of the GNU Lesser General Public
  License as published by the Free Software Foundation; either
  version 2.1 of the License, or (at your option) any later version.

  This library is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
  Lesser General Public License for more details.

  You should have received a copy of the GNU Lesser General Public
  License along with this library; if not, write to the Free Software
  Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
*/

#ifndef EEPROM_h
#define EEPROM_h
#include <Arduino.h>

// Required definitions copied from /system/CH32V00x/SRC/Peripheral/src/ch32v00x_flash.c
/* Flash Control Register bits */
#define CR_OPTPG_Set               ((uint32_t)0x00000010)
#define CR_OPTPG_Reset             ((uint32_t)0xFFFFFFEF)
#define CR_OPTER_Set               ((uint32_t)0x00000020)
#define CR_OPTER_Reset             ((uint32_t)0xFFFFFFDF)
#define CR_STRT_Set                ((uint32_t)0x00000040)
#define CR_LOCK_Set                ((uint32_t)0x00000080)

/* FLASH Keys */
#define FLASH_KEY1                 ((uint32_t)0x45670123)
#define FLASH_KEY2                 ((uint32_t)0xCDEF89AB)

/*
  Storage backends
  ----------------
  A backend tells EEPROMStore where its bytes live. It provides:
    static constexpr size_t capacity;          number of bytes
    static bool available(void);               false if the storage cannot be used
    static void load(uint8_t *data);           copy capacity bytes from storage into data
    static bool store(const uint8_t *data);    write capacity bytes to storage, true if verified
  Two EEPROMStore objects with the same backend share (and overwrite) the same storage.
*/

// User option bytes area at 0x1FFFF800. Each data byte is stored with its inverse.
// Survives uploading a new sketch, but every commit() also rewrites the chip's read protection,
// write protection and user configuration bytes.
// Not supported (yet) on CH32V10x and CH32L10x, whose SDKs use a different write method:
// there available() is false, so begin() leaves length() at 0 and the flash is never written.
#if !defined(CH32V10x) && !defined(CH32L10x)
#define EEPROM_HAS_OPTION_BYTES
#endif

struct EEPROM_OptionBytes {
#if defined(CH32VM00X) || defined(CH32X035)
  static constexpr size_t capacity = 122;   // 256B area: 2 + (256-16)/2
#elif defined(CH32V20x) || defined(CH32V30x)
  static constexpr size_t capacity = 58;    // 128B area: 2 + (128-16)/2  (not yet verified on hardware)
#else
  static constexpr size_t capacity = 26;    // 64B area on CH32V003: 2 + (64-16)/2
#endif
#if defined(EEPROM_HAS_OPTION_BYTES)
  static bool available(void) { return true; }
#else
  static bool available(void) { return false; }   // not supported on this chip: begin() leaves length() at 0
#endif
  static void load(uint8_t *data);
  static bool store(const uint8_t *data);
};

// Code flash: all series except CH32V00x, CH32VM00X and CH32X035 (which use their larger option byte area).
// EEPROM_FLASH_ERASE_PAGE is the smallest block the chip can erase.
#if defined(CH32V20x) || defined(CH32V30x) || defined(CH32L10x)
  #define EEPROM_HAS_CODE_FLASH
  #define EEPROM_FLASH_ERASE_PAGE 256     // fast page erase
#elif defined(CH32V10x)
  #define EEPROM_HAS_CODE_FLASH
  #define EEPROM_FLASH_ERASE_PAGE 1024    // standard page erase
#elif defined(CH32V4x7)
  #define EEPROM_HAS_CODE_FLASH
  #define EEPROM_FLASH_ERASE_PAGE 4096    // standard page erase (no 256-byte fast erase on this chip)
#endif

#if defined(EEPROM_HAS_CODE_FLASH)
#define EEPROM_FLASH_PAGE 256             // unit for the size of a code flash area

namespace EEPROM_detail {
  // fromEnd: distance in bytes from the end of code flash to the start of the area
  bool codeFlashAvailable(uint32_t fromEnd);
  void codeFlashLoad(uint32_t fromEnd, uint8_t *data, size_t size);
  bool codeFlashStore(uint32_t fromEnd, const uint8_t *data, size_t size);
}

// Size bytes at the end of code flash, OffsetFromEnd bytes below the end.
// Size is a multiple of 256; OffsetFromEnd a multiple of EEPROM_FLASH_ERASE_PAGE (256, or 1 KB on V10x, 4 KB on V4x7).
// E.g. EEPROM_CodeFlash<1024> is the last 1 KB, EEPROM_CodeFlash<512, 1024> the 512 bytes below that (V20x/V30x/L10x).
// An area takes up whole erase pages: on the V4x7 EEPROM_CodeFlash<1024> keeps its data in the top 1 KB of the
// last 4 KB page, and commit() erases that whole page. Areas of different objects must not share an erase page.
// Only pages that changed are erased and rewritten. The data survives uploading a new sketch only
// if the uploader does not erase the whole chip.
template<size_t Size = 1024, size_t OffsetFromEnd = 0>
struct EEPROM_CodeFlash {
  static_assert(Size > 0 && Size % EEPROM_FLASH_PAGE == 0, "EEPROM_CodeFlash: Size must be a non-zero multiple of 256");
  static_assert(OffsetFromEnd % EEPROM_FLASH_ERASE_PAGE == 0, "EEPROM_CodeFlash: OffsetFromEnd must be a multiple of EEPROM_FLASH_ERASE_PAGE");
  static constexpr size_t capacity = Size;
  static bool available(void) { return EEPROM_detail::codeFlashAvailable(Size + OffsetFromEnd); }
  static void load(uint8_t *data) { EEPROM_detail::codeFlashLoad(Size + OffsetFromEnd, data, Size); }
  static bool store(const uint8_t *data) { return EEPROM_detail::codeFlashStore(Size + OffsetFromEnd, data, Size); }
};
#endif

uint32_t EEPROM_ReadOptionBytes(void);

/*
  EEPROMStore<Backend>: the EEPROM API, with a RAM copy of the storage (no heap).
  begin() loads the RAM copy, read()/write()/get()/put() use it, commit() writes it back.
  There is no destructor: an unused global EEPROM object is then removed by the linker,
  so declaring your own EEPROMStore costs no RAM for the global one.
*/
template<class Backend>
class EEPROMStore {
  public:
    static constexpr size_t capacity = Backend::capacity;

    constexpr EEPROMStore(void) {}

    void begin(void) {
      if (_size == 0) {
        if (!Backend::available())
          return;           // length() stays 0, commit() returns false
        Backend::load(_data);
        _size = capacity;
      }
      _dirty = false;
    }

    uint8_t * getDataPtr() { _dirty = true; return _size ? _data : nullptr; }
    uint8_t const * getConstDataPtr() const { return _size ? _data : nullptr; }

    // return data0 and data1 option bytes including their inversed values
    static uint32_t ReadOptionBytes(void) { return EEPROM_ReadOptionBytes(); }

    uint8_t read(int const idx) {
      if (idx >= 0 && (size_t)idx < _size)
        return _data[idx];
      return 0;
    }

    // requires commit() to make data stick
    void write(int const idx, uint8_t const val) {
      if (idx >= 0 && (size_t)idx < _size && _data[idx] != val) {
        _dirty = true;
        _data[idx] = val;
      }
    }
    void update(int const idx, uint8_t const val) { write(idx, val); }   // alias for write, added for compatibility

    // requires commit() to make data stick
    void erase(void) {
      _dirty = true;
      for (size_t i = 0; i < _size; i++)
        _data[i] = 0xFF;
    }

    bool commit(void) {
      if (!_dirty)
        return true;
      if (_size == 0 || !Backend::store(_data))
        return false;
      _dirty = false;
      return true;
    }

    bool end(void) {
      bool retval = commit();
      _size = 0;
      return retval;
    }

    template<typename T>
    T &get(int const address, T &t) {
      if (address < 0 || address + sizeof(T) > _size)
        return t;
      memcpy((uint8_t*) &t, _data + address, sizeof(T));
      return t;
    }

    template<typename T>
    const T &put(int const address, const T &t) {
      if (address < 0 || address + sizeof(T) > _size)
        return t;
      if (memcmp(_data + address, (const uint8_t*)&t, sizeof(T)) != 0) {
        _dirty = true;
        memcpy(_data + address, (const uint8_t*)&t, sizeof(T));
      }
      return t;
    }

    size_t length() { return _size; }

    uint8_t& operator[](int const address) { return getDataPtr()[address]; }
    uint8_t const & operator[](int const address) const { return getConstDataPtr()[address]; }

  protected:
    alignas(4) uint8_t _data[capacity] = {};    // word aligned: the code flash backend programs it as uint32_t words
    bool _dirty = false;
    size_t _size = 0;
};

// Default backend of the global EEPROM object
#if defined(EEPROM_HAS_CODE_FLASH)
using EEPROM_DefaultBackend = EEPROM_CodeFlash<>;   // last 1 KB of code flash
#else
using EEPROM_DefaultBackend = EEPROM_OptionBytes;
#endif
using EEPROMClass = EEPROMStore<EEPROM_DefaultBackend>;

#if !defined(NO_GLOBAL_INSTANCES) && !defined(NO_GLOBAL_EEPROM)
extern EEPROMClass EEPROM;
#endif

#endif		// #ifndef EEPROM_h
