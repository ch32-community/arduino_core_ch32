## CH32V305FBP6 (WCH CH32V305F-R0 EVT board) ##

Select **Tools > Board > CH32V30x** and **Tools > Board select > CH32V305FBP6 EVT (CH32V305F-R0)**.

- CH32V305FBP6: QingKe V4F, 128 KB flash, 32 KB RAM, TSSOP20.
- The board has an 8 MHz crystal on PD0/PD1. Select a `... External` clock (up to 144 MHz) to use it.
- Board schematic: [openwch/ch32v307 EVT/PUB/SCHPCB/CH32V305FBP6-R0](https://github.com/openwch/ch32v307/tree/main/EVT/PUB/SCHPCB/CH32V305FBP6-R0).


### PINOUT ###

CH32V305FBP6 TSSOP20 pinout, with Arduino pin numbers
```
                         +-----v-----+
                 NRST  1-+           +-20 PD1 OSC_OUT (8 MHz crystal)
A0/D0 PA1 + A1/D1 PA5  2-+           +-19 PD0 OSC_IN  (8 MHz crystal)
     D6 PB10 TX3/SCL2  3-+           +-18 GND
     D7 PB11 RX3/SDA2  4-+           +-17 PB7 D5 SDA1/RX1'/USB DP
           D8 PB12 SS  5-+           +-16 PB6 D4 SCL1/TX1'/USB DM
          D9 PB13 SCK  6-+           +-15 PA14 SWCLK
        D10 PB14 MISO  7-+           +-14 VDD 3.3 V
    D11 PB15 MOSI/TX1  8-+           +-13 PA9 D3 + PA13 SWDIO
              D12 PC6  9-+           +-12 PC9 D15 + PA8 D2 RX1
              D13 PC7 10-+           +-11 PC8 D14
                         +-----------+
```

| Arduino | GPIO | Pin | Functions |
| :-- | :-- | :-: | :-- |
| D0, A0 | PA1  | 2  | ADC_IN1, TIM2_CH2 |
| D1, A1 | PA5  | 2  | ADC_IN5, DAC_OUT2 (`PA5_ALT2`) |
| D2     | PA8  | 12 | TIM1_CH1, USART1_RX (`Serial1`) |
| D3     | PA9  | 13 | TIM1_CH2 (also the SWDIO pin) |
| D4     | PB6  | 16 | I2C1_SCL (`Wire`), TIM4_CH1, USART1_TX (alternative), USBHS D- |
| D5     | PB7  | 17 | I2C1_SDA (`Wire`), TIM4_CH2, USART1_RX (alternative), USBHS D+ |
| D6     | PB10 | 3  | USART3_TX (`Serial`), I2C2_SCL |
| D7     | PB11 | 4  | USART3_RX (`Serial`), I2C2_SDA |
| D8     | PB12 | 5  | SPI2_NSS (`SS`) |
| D9     | PB13 | 6  | SPI2_SCK, TIM1_CH1N |
| D10    | PB14 | 7  | SPI2_MISO, TIM1_CH2N |
| D11    | PB15 | 8  | SPI2_MOSI, TIM1_CH3N, USART1_TX (`Serial1`) |
| D12    | PC6  | 9  | TIM8_CH1 |
| D13    | PC7  | 10 | TIM8_CH2 |
| D14    | PC8  | 11 | TIM8_CH3 |
| D15    | PC9  | 12 | TIM8_CH4 |


### MAIN FEATURES/LIMITATIONS ###

 - 16 I/O pins. `Serial` (USART3), `Serial1` (USART1), `Wire` (I2C1 or I2C2), `SPI` (SPI2),
   two ADC inputs, one DAC output and PWM on 12 pins.
 - **Shared pins.** Three package pins carry two GPIOs each:
   pin 2 = PA1 + PA5, pin 12 = PA8 + PC9, pin 13 = PA9 + PA13 (SWDIO).
   Only use one GPIO of a shared pin as an output, and leave the other as an input.
 - **SWDIO.** PA9 shares pin 13 with SWDIO. Driving PA9 can stop the WCH-LinkE from
   connecting. To recover, use the WCH-LinkUtility option "Clear All Code by Power Off".
 - `Serial` is USART3 on PB10 (TX) / PB11 (RX), the board's console port. Connect it to
   the RX/TX pins of a WCH-LinkE or another USB-serial adapter.
 - `Serial1` is USART1 on PB15 (TX) / PA8 (RX). It shares PB15 with `SPI` MOSI.
   Call `Serial1.setTx(PB6); Serial1.setRx(PB7);` before `begin()` to use PB6/PB7 instead.
   Choose "Multiple (Serial1-Serial8)" in **Tools > Serial** to use `Serial1` next to `Serial`.
   Serial2 and Serial4-Serial8 have no pins on this package.
 - `Wire` is I2C1 on PB6 (SCL) / PB7 (SDA), shared with the USB ports.
   `Wire.setSDA(PB11); Wire.setSCL(PB10);` selects I2C2 instead, which shares the `Serial` pins.
 - **USB.** The USB-C and the USB-A sockets are wired in parallel to PB6 (D-) / PB7 (D+), the
   USBHS port, and share the 5 V line. Select **Tools > USB support > Adafruit TinyUSB with USBHS**;
   USBFS uses PA11/PA12, which this package does not have, so that option stops with an error.
   Use one socket at a time, and nothing else on PB6/PB7 (`Wire`, `Serial1` on PB6/PB7, the LED jumpers) while USB is in use.
 - `SPI` is SPI2 on PB13 (SCK), PB14 (MISO), PB15 (MOSI), PB12 (SS). SPI1 has no MISO/MOSI on this package.
 - **LEDs.** The board's two user LEDs are not connected to the chip, so `LED_BUILTIN` is not
   defined. Connect them to I/O pins with jumper wires; Zephyr uses PB6/PB7 (active low).
 - Upload with a WCH-LinkE on SWDIO (pin 13) and SWCLK (pin 15).
