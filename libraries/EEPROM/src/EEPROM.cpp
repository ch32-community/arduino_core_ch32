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

  CH32V20x/V30x do not use the option bytes: they keep EEPROM_FLASH_SIZE (default 1024) bytes in the last
  page(s) of code flash, see the CH32V20x/CH32V30x section below.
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

#if defined(EEPROM_IN_CODE_FLASH)
/*
  CH32V20x/CH32V30x (issue #75): the 128B option byte area only gives 58 usable bytes and needs option byte
  erase/rewrite of RDPR/USER/WRPR on every commit. Instead, like the original WCH core (openwch/arduino_core_ch32),
  the last EEPROM_FLASH_SIZE bytes of code flash (as configured by upload.maximum_size) are used.
  Erase/program uses the 256-byte fast page functions, which are identical in ch32v20x_flash.c and
  ch32v30x_flash.c (except FLASH_Lock_Fast(), see below).
  - Only 256-byte pages whose content changed are erased and rewritten (less wear, faster commit).
  - Above 120 MHz HCLK must be halved while the flash is erased or programmed (shared V2x/V3x RM, flash chapter).
    Interrupts are disabled for one 256-byte page at a time (~18 ms on a V307); millis()/micros() miss
    the ticks of that time, so they fall behind by the total write time.
  - begin() refuses to use the area (length() == 0) when the sketch itself extends into it.
  - The data survives a re-upload only if the uploader does not mass-erase the chip.
*/
#define EEPROM_FAST_PAGE 256

extern "C" char __FLASH_SIZE[];                     // --defsym from platform.txt (upload.maximum_size)
extern "C" char _data_lma[], _data_vma[], _edata[]; // from Link.ld

// Offset of the EEPROM area from the start of code flash
static inline uint32_t eepromOffset(void)
{
  return (uint32_t)__FLASH_SIZE - EEPROM_FLASH_SIZE;
}

// Address used for access: FLASH_BASE is the 0x08000000 alias of code flash
static inline uint32_t eepromAddr(void)
{
  return FLASH_BASE + eepromOffset();
}

// true when the flash image (text + rodata + .data init values) ends below the EEPROM area.
// Link.ld places the image at 0x00000000 (not at the FLASH_BASE alias), so compare offsets.
static bool eepromAreaFree(void)
{
  uint32_t imageEnd = (uint32_t)_data_lma + (uint32_t)(_edata - _data_vma);
  return imageEnd <= eepromOffset();
}

// Let any byte in a UART shift register finish before HCLK (and so PCLK/baudrate) is halved.
// Only UARTs whose clock is enabled are touched, so absent ones (e.g. UART6-8 on a V303) are never read.
static void eepromWaitUartsIdle(void)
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

// Erases and programs one 256-byte page. Above 120 MHz HCLK is halved and interrupts are off for
// just this page (~18 ms on a V307), not for the whole commit.
static void eepromWritePage(uint32_t pageAddr, const uint8_t *src)
{
  const uint32_t cfgr0 = RCC->CFGR0;
  const bool halve = SystemCoreClock > 120000000UL;
  uint32_t gintenr = 0;

  if (halve) {
    eepromWaitUartsIdle();
    // Remember the caller's interrupt state. Sketches run in user mode, where mstatus cannot be
    // read (it traps); CSR 0x800 (gintenr) is QingKe's user-mode view of its MIE/MPIE bits,
    // the same register __enable_irq()/__disable_irq() write.
    __asm__ volatile ("csrr %0, 0x800" : "=r"(gintenr));
    noInterrupts();
    RCC->CFGR0 = (cfgr0 & ~RCC_HPRE) | RCC_HPRE_DIV2;
  }
  FLASH_ErasePage_Fast(pageAddr);
  FLASH_ProgramPage_Fast(pageAddr, (uint32_t *)src);
  if (halve) {
    RCC->CFGR0 = cfgr0;
    if (gintenr & 0x8)    // MIE
      interrupts();
  }
}

static bool eepromCommitFlash(const uint8_t *data, size_t size)
{
  const uint32_t addr = eepromAddr();
  FLASH_Unlock_Fast();    // unlocks both the FPEC (KEYR) and fast mode (MODEKEYR)
  for (uint32_t p = 0; p < size; p += EEPROM_FAST_PAGE) {
    if (memcmp(data + p, (const void *)(addr + p), EEPROM_FAST_PAGE) == 0)
      continue;     // page unchanged, save an erase cycle
    eepromWritePage(addr + p, data + p);
  }
  // V20x FLASH_Lock_Fast() sets LOCK, V30x sets only FLOCK: set both so neither stays unlocked
  FLASH_Lock_Fast();
  FLASH_Lock();
  return memcmp(data, (const void *)addr, size) == 0;
}
#endif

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
#if defined(EEPROM_IN_CODE_FLASH)
  if(_size == 0)
  {
    if(!eepromAreaFree())
      return;       // sketch reaches into the EEPROM area: leave length() == 0
    _size = _capacity;
    memcpy(_data, (const void *)eepromAddr(), _size);
  }
#else
  if(_size == 0)
  {
    _size = _capacity;

    // Copy data from the option byte words
    // Using a simple (uint8_t) cast will ignore the inversed value in the second half-word
    uint16_t *ob16p=(uint16_t *)OB_BASE;
    _data[0]=(uint8_t)ob16p[2];   // simple cast ignores the inversed second half-word
    _data[1]=(uint8_t)ob16p[3];   // simple cast ignores the inversed second half-word
    for(size_t i=2; i<_size; i++)
      _data[i]=(uint8_t)ob16p[OB_AVAIL_DATA_START+(i-2)];
  }
#endif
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
#if defined(EEPROM_IN_CODE_FLASH)
  if(!_dirty)
    return(true);
  if(_size == 0)
    return(false);
  bool ok = eepromCommitFlash(_data, _size);
  if(ok)
    _dirty = false;
  return(ok);
#else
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
  hold32p[1]=_data[0]+(_data[1]<<16);	// Copy in the two Data values that are not reserved
  hold32p[2]=ob32p[2];    // Copy WRPR0 and WEPR1
  hold32p[3]=ob32p[3];    // Copy reserved WRPR2 and WEPR3

  // Unlock both the general Flash and the User-selected words
  FLASH->KEYR = FLASH_KEY1;
  FLASH->KEYR = FLASH_KEY2;
  FLASH->OBKEYR = FLASH_KEY1;
  FLASH->OBKEYR = FLASH_KEY2;

  FLASH->CTLR |= CR_OPTER_Set;        // OBER RW Perform user-selected word erasure	
  FLASH->CTLR |= CR_STRT_Set;         // STRT RW1 Start. Set 1 to start an erase action,hw automatically clears to 0
  while (FLASH->STATR & FLASH_BUSY);  // Wait for flash operation to be done
  FLASH->CTLR &= CR_OPTER_Reset;      // Disable erasure mode	

  // Write the held values back one-by-one
  FLASH->CTLR |= CR_OPTPG_Set;   			// OBG  RW Perform user-selected word programming
  uint16_t *ob16p=(uint16_t *)OB_BASE;
  for (size_t i=0;i<sizeof(hold)/sizeof(hold[0]); i++) {
    ob16p[i]=hold[i];
    while (FLASH->STATR & FLASH_BUSY);	// Wait for flash operation to be done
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
  return(true);
#endif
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