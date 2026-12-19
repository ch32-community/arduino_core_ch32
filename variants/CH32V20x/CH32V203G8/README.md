## CH32V203F8P6 ##


### PINOUT ###

CH32V203G8R6 QSOP28 PINOUT
```
                          +-----v-----+
            SWCLK/D14~  1-+PA14   PA12+-28  D12/CTX/UDP1 = PA13/SWD
          UDM/SCL/D22~  2-+PB6    PA11+-27 ~D11/CRX/UDM1
          UDP/SDA/D23~  3-+PB7    PA10+-26 ~D10/RX
                BOOT0   4-+BOOT0   PA9+-25 ~D9/TX
                  D24~  5-+PB8     PA8+-24 ~D8
                  VCC   6-+VDD    PB15+-23 ~D31/OP1P0
                  GND   7-+VSS    PB14+-22 ~D30/OP2P0
               /RESET   8-+RST    PB13+-21 ~D29/
           WKUP/A0/D0   9-+PA0    PB12+-20  D28 = PB1/D17/A9/OP1O1
                A1/D1  10-+PA1    PB11+-19  D27/OP1N0
      OP2O0/TX2/A2/D2  11-+PA2    PB10+-18  D26/OP2N0
      OP1O0/RX2/A3/D3  12-+PA3     PA7+-17  D7/A7/MOSI/OP2P1
     OP1N1/MISO/A6/D6  13-+PA6     PA5+-16  D5/A5/SCK/OP2N1
         OP1P1/A8/D16  14-+PB0     PA4+-15  D4/A4/SS/OP2O1
                          +-----------+    
```
BOOT1=GND
PA12/D12/UDP1/CTX=PA13/D13/SWDIO

### MAIN FEATURES/LIMITATIONS ###
 - Max 24 I/O pins: PA0-11, PB0/1/6/7/10-15; PWM/ADC/I2C/2xUART/SPI/CAN/USB/2xOPA
 - RST can not be used as GPIO pin. It only functions as reset pin (active low)
 - SWDIO/SWCLK are on PA13/PA14. PA13 (SWDIO) is shared with PA12/D12/UDP1/CTX. Beware of bricking! 
   When used as GPIO pin, shared pins can not both be output and the programming function can be blocked. 
   To unbrick use WCH Link Utility option "Clear All Code by Power Off".
