/*
  EEPROM - Enables reading and writing to non-volatile storage in the processor.
  
  Ported by Maxint R&D to CH32, based on multiple sources, see EEPROM.h.

  From the CH32V004 Data Sheet:
   "Built-in 1920 bytes of system storage (System FLASH) for system bootloader storage (factory-cured
   bootloader) 64 bytes are used for the system non-volatile configuration information storage area and 64 bytes
   are used for the user select word storage area."
  So next to 16kB of Code FLASH, the chip features 2kB Flash for boot, configuration and storage. That 64 bytes
  user select word storage area is the area we can use to emulate on chip EEPROM memory.

  From the CH32V003 Reference Manual:
   "The user-option bytes is solidified in FLASH and will be reloaded into the corresponding register after system
    reset, and can be erased and programmed by the user at will. The user option bytes information block has a
    total of 8 bytes (4 bytes for write protection, 1 byte for read protection, 1 byte for configuration options, and
    2 bytes for storing user data), and each bit has its inverse code bit for checksum during loading."
   These 8 bytes use 16 bytes of flash. The total storage area page is 64 bytes, leaving 48 bytes available, 
   (including required inverse values). This is 24 bytes that can be used plus the two data0 and data1 bytes. 
   Layout for uint8_t _data[26]: { ob[4], ob[6], ob[16...62] ].

     
  From the CH32X035 Data Sheet:
   "Built-in 3328 bytes system storage area (System FLASH), i.e. BOOT area, for system boot program storage, builtin
   bootstrap loading program. 256-byte system non-volatile configuration information storage area, used for vendor configuration word storage,
   factory-cured, user cannot be modified. 256-byte user-defined information storage area for user-selected word storage."
  So next to 62kB of Code FLASH, the chip features 3kB Flash for boot, configuration and storage. That 256-byte
  user-selected word storage area is the area we can use to emulate on chip EEPROM memory.

  The size of the user-defined information storage area can be different, allowing for a larger emulated EEPROM. 
  For all CH32 chips the starting address is 0x1FFFF800. The first 16 bytes is for configuration + 4-bytes for data0/data1. 
  The remainder can be used for EEPROM values and their inverse. The method to write these bytes can be different per chip. 
     64B  => 2+(64-16)/2=2+24=26B:    CH32V003
     128B => 2+(128-16)/2=2+56=58B:   CH32V103, CH32V20x, CH32V30x/31x
     256B => 2+(256-16)/2=2+120=122B: CH32V002/V004/V006/V007, CH32X033/X035
  Currently tested to work: CH32V003/CH32V002/CH32V006/CH32X033
  (CH32VM00X required updated ch32v00x_flash.c from latest EVT code)

  On all series except CH32V00x/VM00X/X035 the global EEPROM object does not use the option bytes: it keeps
  1024 bytes at the end of code flash, see the code flash backend below. EEPROM_OptionBytes remains
  available on CH32V20x/V30x/V4x7; it is disabled on CH32V10x/L10x.

  Note: for some board the current Arduino core may have incorrect latency set
  V00X RM page 242 suggests this:
    FLASH_ACTLR  [1:0] LATENCY[1:0] RW, reset value is 0 => 0 wait state
    FLASH wait status number.
    00: 0 wait (Recommended 0<=SYSCLK<=15MHz);
    01: 1 wait (Recommended 15<SYSCLK<=24MHz);
    10: 2 wait (Recommended 24<SYSCLK<=48MHz);
    11: Reserved.
  Same for V003 RM page 171; same for X035 RM page 237; different for V103
  Latency is set by subfunction of SetSysClock(). E.g. SetSysClockTo_48MHz_HSI() should set FLASH_Latency_2.
  For some variants it sets to FLASH_Latency_1. For higher clocks latency may need to be even higher.
  Note: V20x/V30x have no ACTLR register???
  //FLASH_SetLatency(FLASH_Latency_2); // TODO: do only where needed

*/
#include <EEPROM.h>

#define OB_AVAIL_DATA_START 8  // first half-word after the 16 configuration bytes (same for all supported chips)

#if defined(CH32V20x) || defined(CH32V30x)
/*
  CH32V20x/V30x flash writes
  - Above 120 MHz HCLK must be halved while the flash is erased or programmed (shared V2x/V3x RM, flash chapter).
    Interrupts are disabled for one flash operation at a time (EEPROM_FLASH_OP): on a V307 a 256-byte
    code flash page takes ~18 ms, an option byte erase ~17 ms and an option byte half-word ~2 ms.
    millis()/micros() miss the ticks of those operations, so they fall behind by the total write time.
    Any byte still in a UART shift register is sent first, as halving HCLK also halves the baudrate.
  - FLASH_Lock_Fast() sets LOCK on V20x but only FLOCK on V30x, so both are set when done.
*/
namespace {

// Let any byte in a UART shift register finish before HCLK (and so PCLK/baudrate) is halved.
// Only UARTs whose clock is enabled are touched, so absent ones (e.g. UART6-8 on a V303) are never read.
void waitUartsIdle(void)
{
  static const struct { USART_TypeDef *uart; volatile uint32_t *enr; uint32_t bit; } uarts[] = {
    { USART1, &RCC->APB2PCENR, RCC_APB2Periph_USART1 },
    { USART2, &RCC->APB1PCENR, RCC_APB1Periph_USART2 },
    { USART3, &RCC->APB1PCENR, RCC_APB1Periph_USART3 },
    { UART4,  &RCC->APB1PCENR, RCC_APB1Periph_UART4 },
#if defined(CH32V30x)
    { UART5,  &RCC->APB1PCENR, RCC_APB1Periph_UART5 },
    { UART6,  &RCC->APB1PCENR, RCC_APB1Periph_UART6 },
    { UART7,  &RCC->APB1PCENR, RCC_APB1Periph_UART7 },
    { UART8,  &RCC->APB1PCENR, RCC_APB1Periph_UART8 },
#endif
  };
  for (const auto &e : uarts) {
    if (!(*e.enr & e.bit))
      continue;
    USART_TypeDef *u = e.uart;
    if (!(u->CTLR1 & USART_CTLR1_UE) || !(u->CTLR1 & USART_CTLR1_TE))
      continue;
    for (uint32_t t = 0; t < 200000UL && !(u->STATR & USART_STATR_TC); t++);
  }
}

// Halves HCLK above 120 MHz for the lifetime of the object, restoring clock and interrupt state afterwards
class FlashWriteClock {
  public:
    FlashWriteClock() : _cfgr0(RCC->CFGR0), _halve(SystemCoreClock > 120000000UL) {
      if (_halve) {
        waitUartsIdle();
        // Remember the caller's interrupt state. Sketches run in user mode, where mstatus cannot be
        // read (it traps); CSR 0x800 (gintenr) is QingKe's user-mode view of its MIE/MPIE bits,
        // the same register __enable_irq()/__disable_irq() write.
        __asm__ volatile ("csrr %0, 0x800" : "=r"(_gintenr));
        noInterrupts();
        RCC->CFGR0 = (_cfgr0 & ~RCC_HPRE) | RCC_HPRE_DIV2;
      }
    }
    ~FlashWriteClock() {
      if (_halve) {
        RCC->CFGR0 = _cfgr0;
        if (_gintenr & 0x8)    // MIE
          interrupts();
      }
    }
    FlashWriteClock(const FlashWriteClock &) = delete;
    FlashWriteClock &operator=(const FlashWriteClock &) = delete;
  private:
    uint32_t _cfgr0;
    uint32_t _gintenr = 0;
    bool _halve;
};

} // namespace
#endif

#if defined(CH32V20x) || defined(CH32V30x) || defined(CH32V4x7)
// The SDK of these chips writes option byte data with an explicit inverse (FLASH_ProgramOptionByteData()),
// instead of relying on the hardware to add it as on the CH32V003
#define EEPROM_OB_EXPLICIT_INVERSE
#endif

namespace {
// Option byte data half-word: value in the low byte, its inverse in the high byte
inline uint16_t obWord(uint8_t v)
{
  return (uint16_t)(((uint16_t)(uint8_t)~v << 8) | v);
}
} // namespace


/*
  Option bytes backend
*/
uint32_t EEPROM_ReadOptionBytes(void)
{ // Read data0 and data1 option bytes
  // These bytes are special, as in that they are 16-bit words, each having their value in the first byte and the inverse value as second byte.
  // Their registers are automatically filled at boot time, so they can be read before calling EEPROM.begin();
   uint32_t uRes=0;
   uRes|=OB->Data0;
   uRes<<=16;
   uRes|=OB->Data1;
   return uRes;
}

// Value of an option byte data half-word. Normally the low byte (the high byte holds the inverse).
// On CH32V20x/V30x/V4x7 an erased half-word reads 0xE339, not 0xFFFF (seen on CH32V307; the SDK's
// FLASH_EraseOptionBytes() writes 0x00FF to make a byte read 0xFF after erasing). A written byte
// always has its inverse in the high byte, so 0xE339 only means "erased": report it as 0xFF.
static inline uint8_t obByte(uint16_t hw)
{
#if defined(EEPROM_OB_EXPLICIT_INVERSE)
  if (hw == 0xE339)
    return 0xFF;
#endif
  return (uint8_t)hw;
}

// Runs one flash operation; on CH32V20x/V30x above 120 MHz with HCLK halved and interrupts off
// for just that operation (erase ~17 ms, option byte half-word ~2 ms, 256-byte page ~18 ms on a V307)
#if defined(CH32V20x) || defined(CH32V30x)
#define EEPROM_FLASH_OP(...) do { FlashWriteClock clock_; __VA_ARGS__; } while (0)
#else
#define EEPROM_FLASH_OP(...) do { __VA_ARGS__; } while (0)
#endif

void EEPROM_OptionBytes::load(uint8_t *data)
{
  // Copy data from the option byte words
  // Using the low byte ignores the inversed value in the second half-word
  const volatile uint16_t *ob16p=(const volatile uint16_t *)OB_BASE;
  data[0]=obByte(ob16p[2]);
  data[1]=obByte(ob16p[3]);
  for(size_t i=2; i<capacity; i++)
    data[i]=obByte(ob16p[(OB_AVAIL_DATA_START-2)+i]);
}

bool EEPROM_OptionBytes::store(const uint8_t *data)
{ // Write the data array to the available area for option bytes
  // Based on example code https://github.com/cnlohr/ch32v003fun/tree/master/examples/optiondata by @cnlohr
#if !defined(EEPROM_HAS_OPTION_BYTES)
  // CH32V10x needs an undocumented register write after each option byte write (see FLASH_ProgramOptionByteData()
  // in ch32v10x_flash.c) and CH32L10x only programs option bytes in fast page mode (FLASH_OptionBytePR()).
  // Rather than risk the read protection and configuration bytes with an untested method, never write.
  (void)data;
  return(false);
#elif defined(CH32VM00X) || defined(CH32X035)
  // As FLASH_OptionBytePR() in the SDK (ch32v00X_flash.c, ch32x035_flash.c): erase the option bytes, then
  // program the whole 256-byte page once in fast page mode, the configuration words included and every
  // byte with its inverse. (Writing the configuration half-words in standard mode first and then fast
  // programming the same page again made commits fail intermittently on a CH32VM00X.)
  const volatile uint32_t *ob32p = (const volatile uint32_t *)OB_BASE;
  const uint32_t cfg0 = ob32p[0];   // RDPR and USER, with their inverses
  const uint32_t cfg2 = ob32p[2];   // WRPR0 and WRPR1
  const uint32_t cfg3 = ob32p[3];   // WRPR2 and WRPR3

  FLASH->KEYR = FLASH_KEY1;
  FLASH->KEYR = FLASH_KEY2;
  FLASH->OBKEYR = FLASH_KEY1;
  FLASH->OBKEYR = FLASH_KEY2;
  FLASH->CTLR |= CR_OPTER_Set;        // erase the option bytes; wait for BSY itself rather than an SDK timeout
  FLASH->CTLR |= CR_STRT_Set;
  while (FLASH->STATR & FLASH_BUSY);
  FLASH->CTLR &= CR_OPTER_Reset;

  FLASH_Unlock_Fast();
  FLASH_BufReset();
  FLASH_BufLoad(OB_BASE + 0, cfg0);
  FLASH_BufLoad(OB_BASE + 4, obWord(data[0]) | ((uint32_t)obWord(data[1]) << 16));   // Data0, Data1
  FLASH_BufLoad(OB_BASE + 8, cfg2);
  FLASH_BufLoad(OB_BASE + 12, cfg3);
  for (size_t i = 2; i < capacity; i += 2)
    FLASH_BufLoad(OB_BASE + (OB_AVAIL_DATA_START + (i - 2)) * 2,
                  obWord(data[i]) | ((uint32_t)obWord(data[i + 1]) << 16));
  FLASH_ProgramPage_Fast(OB_BASE);
  FLASH_Lock_Fast();
  FLASH->CTLR |= CR_LOCK_Set;

  const volatile uint16_t *ob16p = (const volatile uint16_t *)OB_BASE;
  if (obByte(ob16p[2]) != data[0] || obByte(ob16p[3]) != data[1])
    return(false);
  for (size_t i = 2; i < capacity; i++)
    if (obByte(ob16p[(OB_AVAIL_DATA_START - 2) + i]) != data[i])
      return(false);
  return(true);
#else
  volatile uint16_t hold[8];		// array to hold reserved values while erasing
  // The entire data block of the "User-selected words" will be erased
  // so we need to keep a copy of the reserved content for re-writing after erase.
  // Save a few (20) bytes code space by moving 32 bits at a time.
  //  hold[0]=OB->RDPR;       // reserved for read protection
  //  hold[1]=OB->USER;       // reserved for user settings
  //  hold[2]=data0;          // available user data byte (second byte holds inverse)
  //  hold[3]=data1;          // available user data byte (second byte holds inverse)
  //  hold[4]=OB->WRPR0;      // reserved for 16kB write protection
  //  hold[5]=OB->WRPR1;      // reserved for 16kB write protection
  //  hold[6]=OB->WRPR2;      // reserved value
  //  hold[7]=OB->WRPR3;      // reserved value
  uint32_t *hold32p=(uint32_t *)hold;
  uint32_t *ob32p=(uint32_t *)OB_BASE;
  hold32p[0]=ob32p[0];    // Copy RDPR and USER
#if defined(EEPROM_OB_EXPLICIT_INVERSE)
  hold[2]=obWord(data[0]);  // Data0/Data1 with explicit inverse, as the SDK does
  hold[3]=obWord(data[1]);
#else
  hold32p[1]=data[0]+(data[1]<<16);	// Copy in the two Data values that are not reserved
#endif
  hold32p[2]=ob32p[2];    // Copy WRPR0 and WEPR1
  hold32p[3]=ob32p[3];    // Copy reserved WRPR2 and WEPR3

  // Unlock both the general Flash and the User-selected words
  FLASH->KEYR = FLASH_KEY1;
  FLASH->KEYR = FLASH_KEY2;
  FLASH->OBKEYR = FLASH_KEY1;
  FLASH->OBKEYR = FLASH_KEY2;

  FLASH->CTLR |= CR_OPTER_Set;        // OBER RW Perform user-selected word erasure
  EEPROM_FLASH_OP(
    FLASH->CTLR |= CR_STRT_Set;       // STRT RW1 Start. Set 1 to start an erase action,hw automatically clears to 0
    while (FLASH->STATR & FLASH_BUSY) // Wait for flash operation to be done
  );
  FLASH->CTLR &= CR_OPTER_Reset;      // Disable erasure mode

  // Write the held values back one-by-one
  FLASH->CTLR |= CR_OPTPG_Set;   			// OBG  RW Perform user-selected word programming
  volatile uint16_t *ob16p=(volatile uint16_t *)OB_BASE;
  for (size_t i=0;i<sizeof(hold)/sizeof(hold[0]); i++) {
    EEPROM_FLASH_OP(
      ob16p[i]=hold[i];
      while (FLASH->STATR & FLASH_BUSY)	// Wait for flash operation to be done
    );
  }

  // Then write the remainder of the data block
#if defined(EEPROM_OB_EXPLICIT_INVERSE)
  // Standard half-word option byte programming, value plus explicit inverse (fast mode is not supported here).
  // Every byte is written, 0xFF included: an erased half-word reads 0xE339, not 0xFFFF (see obByte()).
  for (size_t i=2;i<capacity; i++) {
    EEPROM_FLASH_OP(
      ob16p[(OB_AVAIL_DATA_START-2)+i]=obWord(data[i]);
      while (FLASH->STATR & FLASH_BUSY)
    );
  }
#else
  // Note that when a byte is written as a word, it automatically gets its inverse value as second byte
  for (size_t i=2;i<capacity; i++) {
    if(data[i]!=0xFF) {
      ob16p[(OB_AVAIL_DATA_START-2)+i]=data[i];
      while (FLASH->STATR & FLASH_BUSY);	// Wait for flash operation to be done
    }
  }
#endif

  FLASH->CTLR &= CR_OPTPG_Reset;			// Disable programming mode
  FLASH->CTLR|=CR_LOCK_Set;				// Lock flash memories again

  // Verify: every half-word must hold the value
  if(obByte(ob16p[2])!=data[0] || obByte(ob16p[3])!=data[1])
    return(false);
  for (size_t i=2;i<capacity; i++)
    if(obByte(ob16p[(OB_AVAIL_DATA_START-2)+i])!=data[i])
      return(false);
  return(true);
#endif
}


#if defined(EEPROM_HAS_CODE_FLASH)
/*
  Code flash backend (all series except CH32V00x/VM00X/X035, issue #75)
  Like the original WCH core (openwch/arduino_core_ch32), the default EEPROM is kept in the last 1 KB of code flash
  instead of the option bytes, whose write method is chip specific and also rewrites RDPR/USER/WRPR.
  Write method per series, as in the original WCH core and the WCH SDK:
   - CH32V20x/V30x: 256-byte fast page erase/program (identical in ch32v20x_flash.c and ch32v30x_flash.c)
   - CH32L10x:      256-byte fast page erase, page buffer loaded a word at a time
   - CH32V10x:      1 KB standard page erase, half-word programming
   - CH32V4x7:      4 KB standard page erase, half-word programming
  - Only erase pages whose part of the area changed are erased and rewritten (less wear, faster commit).
  - available() is false when the sketch itself extends into the erased pages.
  - The data survives a re-upload only if the uploader does not mass-erase the chip.
  - Code flash spans __FLASH_ORIGIN .. __FLASH_ORIGIN + __FLASH_SIZE. __FLASH_ORIGIN is only defined for
    boards with a bootloader below the sketch (CH32V4x7_BOARDS: 0x8000), and is 0 otherwise.
*/
extern "C" char __FLASH_SIZE[];                                 // --defsym from platform.txt (upload.maximum_size)
extern "C" char __FLASH_ORIGIN[] __attribute__((weak));         // --defsym from boards.txt, 0 when not defined
extern "C" char _data_lma[], _data_vma[], _edata[];             // from Link.ld

namespace EEPROM_detail {

static inline uint32_t roundUpToErasePage(uint32_t n)
{
  return (n + EEPROM_FLASH_ERASE_PAGE - 1) & ~(uint32_t)(EEPROM_FLASH_ERASE_PAGE - 1);
}

// Offset of the area from the start of the code flash address space
static inline uint32_t areaOffset(uint32_t fromEnd)
{
  return (uint32_t)__FLASH_ORIGIN + (uint32_t)__FLASH_SIZE - fromEnd;
}

// Address used for access: FLASH_BASE is the 0x08000000 alias of code flash
static inline uint32_t areaAddr(uint32_t fromEnd)
{
  return FLASH_BASE + areaOffset(fromEnd);
}

// True when the erase pages of the area lie within the sketch's flash region and above the flash image
// (text + rodata + .data init values). Link.ld places the image at its offset (0x00000000 + origin),
// not at the FLASH_BASE alias, so offsets are compared.
bool codeFlashAvailable(uint32_t fromEnd)
{
  const uint32_t eraseFromEnd = roundUpToErasePage(fromEnd);
  if (eraseFromEnd > (uint32_t)__FLASH_SIZE)
    return false;
  uint32_t imageEnd = (uint32_t)_data_lma + (uint32_t)(_edata - _data_vma);
  return imageEnd <= areaOffset(eraseFromEnd);
}

void codeFlashLoad(uint32_t fromEnd, uint8_t *data, size_t size)
{
  memcpy(data, (const void *)areaAddr(fromEnd), size);
}

bool codeFlashStore(uint32_t fromEnd, const uint8_t *data, size_t size)
{
  const uint32_t addr = areaAddr(fromEnd);
  bool ok = true;

#if defined(CH32V20x) || defined(CH32V30x)
  FLASH_Unlock_Fast();      // unlocks both the FPEC (KEYR) and fast mode (MODEKEYR)
  for (uint32_t p = 0; p < size; p += EEPROM_FLASH_ERASE_PAGE) {
    if (memcmp(data + p, (const void *)(addr + p), EEPROM_FLASH_ERASE_PAGE) == 0)
      continue;       // page unchanged, save an erase cycle
    // HCLK/2 above 120 MHz with interrupts off for one page at a time (~18 ms on a V307), not the whole commit
    EEPROM_FLASH_OP(
      FLASH_ErasePage_Fast(addr + p);
      FLASH_ProgramPage_Fast(addr + p, (uint32_t *)(data + p))
    );
  }
  FLASH_Lock_Fast();        // V20x: sets LOCK, V30x: only FLOCK
  FLASH_Lock();

#elif defined(CH32L10x)
  FLASH_Unlock_Fast();
  for (uint32_t p = 0; p < size; p += EEPROM_FLASH_ERASE_PAGE) {
    if (memcmp(data + p, (const void *)(addr + p), EEPROM_FLASH_ERASE_PAGE) == 0)
      continue;       // page unchanged, save an erase cycle
    FLASH_ErasePage_Fast(addr + p);
    FLASH_BufReset();
    for (uint32_t i = 0; i < EEPROM_FLASH_ERASE_PAGE; i += 4) {
      uint32_t w;
      memcpy(&w, data + p + i, 4);
      FLASH_BufLoad(addr + p + i, w);
    }
    FLASH_ProgramPage_Fast(addr + p);
  }
  FLASH_Lock_Fast();        // sets FLOCK
  FLASH_Lock();

#else // CH32V10x, CH32V4x7: standard page erase, half-word programming
  // The area may start inside its lowest erase page (e.g. 1 KB in a 4 KB page on the V4x7);
  // the rest of that page belongs to no other area (OffsetFromEnd is a multiple of the erase page).
  const uint32_t end = addr + size;
  FLASH_Unlock();
  FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_WRPRTERR);
  for (uint32_t page = end - roundUpToErasePage(size); ok && page < end; page += EEPROM_FLASH_ERASE_PAGE) {
    const uint32_t from = page < addr ? addr : page;
    const uint32_t to = page + EEPROM_FLASH_ERASE_PAGE;
    const uint8_t *src = data + (from - addr);
    if (memcmp(src, (const void *)from, to - from) == 0)
      continue;       // this page's part of the area is unchanged
    FLASH_ErasePage(page);
    // The SDK's erase timeout is a loop count, which may run out before the erase has finished:
    // wait for the erase itself instead of trusting the returned status
    while (FLASH->STATR & FLASH_FLAG_BSY);
    // Program every half-word, 0xFFFF included: erased flash does not read 0xFFFF on every
    // CH32 (the V307's option bytes read 0xE339), so "already erased" cannot be assumed.
    // The read-back check at the end decides whether the commit succeeded.
    for (uint32_t a = from; ok && a < to; a += 2) {
      uint16_t hw = src[a - from] | (src[a - from + 1] << 8);
      ok = FLASH_ProgramHalfWord(a, hw) == FLASH_COMPLETE;
    }
  }
  FLASH_Lock();
#endif

  return ok && memcmp(data, (const void *)addr, size) == 0;
}

} // namespace EEPROM_detail
#endif


#if !defined(NO_GLOBAL_INSTANCES) && !defined(NO_GLOBAL_EEPROM)
EEPROMClass EEPROM;
#endif
