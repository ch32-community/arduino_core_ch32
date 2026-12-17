#define ARDUINO_MAIN

#include "Arduino.h"
#include "debug.h"

#if defined(USE_TINYUSB) && defined(CH32V20x) && !defined(ARDUINO_CH32V203G6_ADAFRUIT_JAYWALK_UF2)
// Adafruit TinyUSB's CH32V20x 1200 baud touch falls back to TinyUF2's
// convention (magic in BKP DATAR10, then reset) when the board supplies no
// ch32TinyUSBEnterBootloader. Only the Jaywalk TinyUF2 build has a
// bootloader to enter, so elsewhere the touch does nothing. Weak: a variant
// with a bootloader can still define its own.
extern "C" __attribute__((weak)) void ch32TinyUSBEnterBootloader(void) {}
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
