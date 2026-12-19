#define ARDUINO_MAIN

#include "Arduino.h"
#include "debug.h"

#if defined(CH32V20x_D8W)
// ArduinoBLE (libraries/ArduinoBLE): runs the BLE stack after every loop()
extern "C" void CH32_BLE_Task(void) __attribute__((weak));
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
#if defined(CH32V20x_D8W)
        if (CH32_BLE_Task) {
            CH32_BLE_Task();
        }
#endif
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
