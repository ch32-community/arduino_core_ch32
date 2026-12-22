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
  Currently tested to work: CH32V003/CH32V002/CH32V006/CH32X033, CH32V203/CH32V307
  (CH32VM00X required updated ch32v00x_flash.c from latest EVT code)

  CH32V20x/V30x use their 128B user option bytes area (58 bytes), see below.
  TODO: Allow larger EEPROM for CH32V10x. Note: User option bytes storage area is 128B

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

#define OB_AVAIL_DATA_START 8  // valid for CH32V003; how about others? (same for X03x, V20x, V30x, V31x)

#if defined(CH32V20x) || defined(CH32V30x)
/*
  CH32V20x/V30x option bytes (issue #75), tested on CH32V203 (120/144 MHz) and CH32V307 (96/144 MHz):
  - The SDK (FLASH_ProgramOptionByteData()) writes every option byte half-word as value plus explicit
    inverse; the hardware does not add the inverse as on the CH32V003.
  - An erased option byte half-word reads 0xE339, not 0xFFFF (the SDK's FLASH_EraseOptionBytes() writes
    0x00FF to make a byte read 0xFF). So every data byte is written, 0xFF included, and 0xE339 reads as 0xFF.
  - Above 120 MHz HCLK must be halved while the flash is erased or programmed (V2x/V3x RM, flash chapter).
    Interrupts are disabled for one flash operation at a time: ~17 ms for the erase, ~2 ms per half-word
    on a V307, so a full commit takes ~150 ms. millis()/micros() fall behind by that time.
    Any byte still in a UART shift register is sent first, as halving HCLK also halves the baudrate.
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

// Option byte data half-word: value in the low byte, its inverse in the high byte
inline uint16_t obWord(uint8_t v)
{
  return (uint16_t)(((uint16_t)(uint8_t)~v << 8) | v);
}

} // namespace

// Runs one flash operation with HCLK halved and interrupts off above 120 MHz
#define EEPROM_FLASH_OP(...) do { FlashWriteClock clock_; __VA_ARGS__; } while (0)
#else
#define EEPROM_FLASH_OP(...) do { __VA_ARGS__; } while (0)
#endif

// Value of an option byte data half-word: the low byte (the high byte holds the inverse).
// On CH32V20x/V30x an erased half-word reads 0xE339; a written byte always has its inverse in the
// high byte, so 0xE339 only means "erased" and is reported as 0xFF.
static inline uint8_t obByte(uint16_t hw)
{
#if defined(CH32V20x) || defined(CH32V30x)
  if (hw == 0xE339)
    return 0xFF;
#endif
  return (uint8_t)hw;
}

EEPROMClass::EEPROMClass(void) {
}

EEPROMClass::~EEPROMClass() {
  end();
}

uint32_t EEPROMClass::ReadOptionBytes()
{ // Read data0 and data1 option bytes
  // These bytes are special, as in that they are 16-bit words, each having their value in the first byte and the inverse value as second byte.
  // Their registers are automatically filled at boot time, so they can be read before calling EEPROM.begin();
   uint32_t uRes=0;
   uRes|=OB->Data0;
   uRes<<=16;
   uRes|=OB->Data1;
   return uRes;
}


void EEPROMClass::begin(void)
{
  if(_size == 0)
  {
    _size = _capacity;
    
    // Copy data from the option byte words
    // Using a simple (uint8_t) cast will ignore the inversed value in the second half-word
    const volatile uint16_t *ob16p=(const volatile uint16_t *)OB_BASE;
    _data[0]=obByte(ob16p[2]);   // the low byte ignores the inversed second half-word
    _data[1]=obByte(ob16p[3]);
    for(size_t i=2; i<_size; i++)
      _data[i]=obByte(ob16p[OB_AVAIL_DATA_START+(i-2)]);
  }
  _dirty = false;
}


uint8_t * EEPROMClass::getDataPtr() {
  _dirty = true;
  return _size ? _data : nullptr;
}

uint8_t const * EEPROMClass::getConstDataPtr() const {
  return _size ? _data : nullptr;
}

uint8_t EEPROMClass::read( int const idx ) {
  if(idx>=0 && (size_t)idx<_size)
    return(_data[idx]);
  return(0);
}

void EEPROMClass::write( int const idx, uint8_t  const val ) {
  if(idx>=0 && ((size_t)idx<_size) && _data[idx]!=val) {
    _dirty = true;
    _data[idx]=val;
  }
}

void EEPROMClass::erase(void) {
  _dirty = true;
  for (size_t i=0;i<_size; i++)
    _data[i]=0xFF;
}


bool EEPROMClass::commit()
{ // Write the _data array to the available area for option bytes
  // Based on example code https://github.com/cnlohr/ch32v003fun/tree/master/examples/optiondata by @cnlohr
  if(!_dirty || _size == 0)
    return(true);

  volatile uint16_t hold[8]; 		// array to hold reserved values while erasing
  // The entire 64 byte data block of the "User-selected words" will be erased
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
#if defined(CH32V20x) || defined(CH32V30x)
  hold[2]=obWord(_data[0]);  // Data0/Data1 with explicit inverse, as the SDK does
  hold[3]=obWord(_data[1]);
#else
  hold32p[1]=_data[0]+(_data[1]<<16);	// Copy in the two Data values that are not reserved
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
  // Note that when a byte is written as a word, it automatically gets its inverse value as second byte
  if(_size)
  {
#if defined(CH32VM00X) || defined(CH32X035)
    // To write to the larger 256B option byte area of V00X, we use fast page programming as shown by EVT EXAM code
    // (see FLASH_OptionBytePR() in /EVT/EXAM/SRC/Peripheral/src/ch32v00X_flash.c)
    // Tested OK for V002/V006. X035 seems similar, but first needs testing 
    FLASH_Unlock_Fast();
    FLASH_BufReset();
    for (size_t i=2;i<_size; i++) {
      uint32_t val;
      val=_data[i+1]<<16 | _data[i];
      FLASH_BufLoad((OB_BASE + (OB_AVAIL_DATA_START + (i-2))*2), val);
      i++;
    }
    FLASH_ProgramPage_Fast(OB_BASE);
    FLASH_Lock_Fast();
#elif defined(CH32V20x) || defined(CH32V30x)
    // Value plus explicit inverse; every byte is written, 0xFF included (erased reads 0xE339, see obByte())
    for (size_t i=2;i<_size; i++) {
      EEPROM_FLASH_OP(
        ob16p[OB_AVAIL_DATA_START+(i-2)]=obWord(_data[i]);
        while (FLASH->STATR & FLASH_BUSY)
      );
    }
#else
    uint16_t *ob16p=(uint16_t *)OB_BASE;
    for (size_t i=2;i<_size; i++) {
      if(_data[i]!=0xFF) {
        ob16p[OB_AVAIL_DATA_START+(i-2)]=_data[i];
        while (FLASH->STATR & FLASH_BUSY);	// Wait for flash operation to be done
      }
    }
#endif
  }

  FLASH->CTLR &= CR_OPTPG_Reset;			// Disable programming mode
  FLASH->CTLR|=CR_LOCK_Set;				// Lock flash memories again

#if defined(CH32V20x) || defined(CH32V30x)
  // Read back: commit() only succeeds if every byte holds its value
  if(obByte(ob16p[2])!=_data[0] || obByte(ob16p[3])!=_data[1])
    return(false);
  for (size_t i=2;i<_size; i++)
    if(obByte(ob16p[OB_AVAIL_DATA_START+(i-2)])!=_data[i])
      return(false);
#endif
  _dirty = false;
  return(true);
}

bool EEPROMClass::end() {
  bool retval;

  retval = commit();
  _size = 0;
  return(retval);
}

#if !defined(NO_GLOBAL_INSTANCES) && !defined(NO_GLOBAL_EEPROM)
EEPROMClass EEPROM;
#endif