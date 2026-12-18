#define ARDUINO_MAIN

#include "Arduino.h"
#include "debug.h"

#if defined(USE_TINYUSB)
// Adafruit TinyUSB calls this on a 1200 baud touch (CDC 0 closed at 1200
// baud). With a TinyUF2 upload method (USE_TINYUF2, set in boards.txt) the
// sketch sits after the bootloader, so enter it; otherwise do nothing, which
// also stops TinyUSB's own CH32V20x fallback from resetting the board. Weak:
// a variant with another bootloader can define its own.
extern "C" __attribute__((weak)) void ch32TinyUSBEnterBootloader(void)
{
#if defined(USE_TINYUF2)
#if !defined(BKP_BASE)
#error "USE_TINYUF2: this series has no backup registers for TinyUF2's double-tap magic"
#endif
  // TinyUF2 stays in the bootloader when backup register DATAR10 holds its
  // double-tap magic (0xf01669ef, cut to 16 bits) at reset.
#if defined(CH32V4x7) || defined(CH32L10x)
  RCC->PB1PCENR |= RCC_BKPEN | RCC_PWREN;
#else
  RCC->APB1PCENR |= RCC_BKPEN | RCC_PWREN;
#endif
  PWR->CTLR |= PWR_CTLR_DBP;
  BKP->DATAR10 = 0xF016;
  NVIC_SystemReset();
#endif
}
#endif


/*
 * \brief Main entry point of Arduino application
 */
int main( void )
{
    pre_init( );
#if defined(CH32V467)
    psramInit();
#endif
#if defined(USE_TINYUSB)
    if (TinyUSB_Device_Init) {
        TinyUSB_Device_Init(0);
    }
#endif
    setup( );
  
    do {
        loop( );
#if defined(USE_TINYUSB)
        if (TinyUSB_Device_Task) {
            TinyUSB_Device_Task();
        }
        if (TinyUSB_Device_FlushCDC) {
            TinyUSB_Device_FlushCDC();
        }
#endif
    } while (1);

    return 0;
}
