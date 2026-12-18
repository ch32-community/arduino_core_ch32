/**
  ******************************************************************************
  * @file    twi.c
  * @author  WI6LABS
  * @version V1.0.0
  * @date    01-August-2016
  * @brief   provide the TWI interface
  *
  ******************************************************************************
  * @attention
  *
  * <h2><center>&copy; COPYRIGHT(c) 2016 STMicroelectronics</center></h2>
  *
  * Redistribution and use in source and binary forms, with or without modification,
  * are permitted provided that the following conditions are met:
  *   1. Redistributions of source code must retain the above copyright notice,
  *      this list of conditions and the following disclaimer.
  *   2. Redistributions in binary form must reproduce the above copyright notice,
  *      this list of conditions and the following disclaimer in the documentation
  *      and/or other materials provided with the distribution.
  *   3. Neither the name of STMicroelectronics nor the names of its contributors
  *      may be used to endorse or promote products derived from this software
  *      without specific prior written permission.
  *
  * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
  * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
  * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
  * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
  * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
  * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
  * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
  * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
  * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
  * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
  *
  ******************************************************************************
  Modified 6 june 2023 by Temperslee to support wch's risc-v chips
  */
#include "core_debug.h"
#include "utility/twi.h"
#include "clock.h"  // MxRD 261019: for definition of extern uint64_t GetTick(void);
#include "PinAF_ch32yyxx.h"

#if !defined(WIRE_I3C)
#include "Arduino.h"
#ifdef __cplusplus
extern "C" {
#endif

//extern uint64_t GetTick(void);

/* Private Defines */

/// @brief I2C timeout in tick unit
#ifndef I2C_TIMEOUT_TICK
#define I2C_TIMEOUT_TICK        3      // MMOLE first used 10ms, now even much shorter timeout to facilitate I2C scanning
//#define I2C_TIMEOUT_TICK        100
#endif

/*  Family specific description for I2C */
typedef enum {
#if defined(I2C1_BASE)
  I2C1_INDEX,
#endif
#if defined(I2C2_BASE)
  I2C2_INDEX,
#endif
  I2C_NUM
} i2c_index_t;

/* Private Variables */
static i2c_t *owners[I2C_NUM];

static i2c_index_t i2c_index(I2C_TypeDef *bus)
{
#if defined(I2C1_BASE)
  if (bus == I2C1)
    return I2C1_INDEX;
#endif
#if defined(I2C2_BASE)
  if (bus == I2C2)
    return I2C2_INDEX;
#endif
  return I2C_NUM;
}

// Bus clear from TwoWire::recoverBus (Wire.cpp), based on UM10204 section 3.1.16
// and https://bits4device.wordpress.com/2017/07/28/i2c-bus-recovery/.
// Clear a stuck bus only after claiming it. A second instance must not
// reconfigure the active owner's SDA pin or pulse its clock.
static void recover_bus(i2c_t *obj)
{
  pinMode(pinNametoDigitalPin(obj->sda), INPUT);
  if (digitalReadFast(obj->sda) == LOW) {
    pinMode(pinNametoDigitalPin(obj->scl), OUTPUT_OD);
    for (int i = 0; i < 20; ++i) {
      digitalWriteFast(obj->scl, LOW);
      delayMicroseconds(10);
      digitalWriteFast(obj->scl, HIGH);
      delayMicroseconds(10);
    }
    pinMode(pinNametoDigitalPin(obj->scl), INPUT);
  }
}


/**
* @brief Compute I2C timing according current I2C clock source and
required I2C clock.
* @param  obj : pointer to i2c_t structure
* @param frequency
 Required I2C clock in Hz.
* @retval I2C timing or 0 in case of error.
*/
static uint32_t i2c_getTiming(i2c_t *obj, uint32_t frequency)
{
  (void)obj; // TODO: See why the i2c_t obj is unused and if it can be removed from the function args
  uint32_t ret = 0;
  uint32_t i2c_speed = 0;
  if (frequency <= 100000) {
    i2c_speed = 100000;
  } else if (frequency <= 400000) {
    i2c_speed = 400000;
  } else if (frequency <= 1000000) {
    i2c_speed = 1000000;
  }
  ret = i2c_speed;
  return ret;
}

/**
  * @brief  Default init and setup GPIO and I2C peripheral
  * @param  obj : pointer to i2c_t structure
  * @retval none
  */
void i2c_init(i2c_t *obj)
{
  i2c_custom_init(obj, 100000, I2C_AcknowledgedAddress_7bit, 0x33);
}

/**
  * @brief  Initialize and setup GPIO and I2C peripheral
  * @param  obj : pointer to i2c_t structure
  * @param  timing : one of the i2c_timing_e
  * @param  addressingMode : I2C_AcknowledgedAddress_7bit or I2C_AcknowledgedAddress_10bit
  * @param  ownAddress : device address
  * @retval none
  */
void i2c_custom_init(i2c_t *obj, uint32_t timing, uint32_t addressingMode, uint32_t ownAddress)
{
  if (obj != NULL) 
  {
    I2C_HandleTypeDef *handle = &(obj->handle);
    // Determine the I2C to use
    I2C_TypeDef *i2c_sda = pinmap_peripheral(obj->sda, PinMap_I2C_SDA);
    I2C_TypeDef *i2c_scl = pinmap_peripheral(obj->scl, PinMap_I2C_SCL);

    //Pins SDA/SCL must not be NP
    if (i2c_sda == NP || i2c_scl == NP) 
    {
      core_debug("ERROR: at least one I2C pin has no peripheral\n");
    } 
    else 
    {

      I2C_TypeDef *bus = pinmap_merge_peripheral(i2c_sda, i2c_scl);
      i2c_index_t index = i2c_index(bus);
      if (index == I2C_NUM)
      {
        core_debug("ERROR: I2C pins mismatch\n");
      } 
      else 
      {
        if (owners[index] && owners[index] != obj)
          return;
        owners[index] = obj;
        obj->i2c = bus;
#if OPT_I2C_SLAVE
        if (!obj->isMaster && obj->prepareRx)
          obj->prepareRx(obj);
#endif
        if (obj->isMaster)
          recover_bus(obj);

#if defined I2C1_BASE
        // Enable I2C1 clock if not done
        if (obj->i2c == I2C1) 
        {
          #if defined(CH32L10x) || defined(CH32VM00X)
            RCC_PB1PeriphResetCmd(RCC_PB1Periph_I2C1, ENABLE);
            RCC_PB1PeriphResetCmd(RCC_PB1Periph_I2C1, DISABLE);
            RCC_PB1PeriphClockCmd(RCC_PB1Periph_I2C1, ENABLE);
          #else
            RCC_APB1PeriphResetCmd(RCC_APB1Periph_I2C1, ENABLE);
            RCC_APB1PeriphResetCmd(RCC_APB1Periph_I2C1, DISABLE);
            RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C1, ENABLE);
          #endif

          obj->irq = I2C1_EV_IRQn;
          obj->irqER = I2C1_ER_IRQn;
        }
#endif // I2C1_BASE
#if defined I2C2_BASE
        // Enable I2C2 clock if not done
        if (obj->i2c == I2C2) 
        {
          #if defined(CH32L10x) || defined(CH32VM00X)
            RCC_PB1PeriphResetCmd(RCC_PB1Periph_I2C2, ENABLE);
            RCC_PB1PeriphResetCmd(RCC_PB1Periph_I2C2, DISABLE);
            RCC_PB1PeriphClockCmd(RCC_PB1Periph_I2C2, ENABLE );
          #else
            RCC_APB1PeriphResetCmd(RCC_APB1Periph_I2C2, ENABLE);
            RCC_APB1PeriphResetCmd(RCC_APB1Periph_I2C2, DISABLE);
            RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C2, ENABLE );
          #endif

          obj->irq = I2C2_EV_IRQn;
          obj->irqER = I2C2_ER_IRQn;
        }
#endif // I2C2_BASE


        /* Configure I2C GPIO pins */
        pinmap_pinout(obj->scl, PinMap_I2C_SCL);
        pinmap_pinout(obj->sda, PinMap_I2C_SDA);

        handle->Instance                 = obj->i2c;
        handle->Init.I2C_ClockSpeed      = i2c_getTiming(obj, timing);
        handle->Init.I2C_Mode            = I2C_Mode_I2C;
        /* Fast mode uses PCLK1 / (3 * CCR) at 2:1, giving an exact
           400 kHz divider at 48 MHz. Standard mode ignores this field. */
        handle->Init.I2C_DutyCycle       = I2C_DutyCycle_2;
        handle->Init.I2C_OwnAddress1     = ownAddress;
        handle->Init.I2C_Ack             = I2C_Ack_Enable;
        handle->Init.I2C_AcknowledgedAddress = addressingMode;

        I2C_Init(obj->i2c, &handle->Init);
#if OPT_I2C_SLAVE
        if (!obj->isMaster) {
          obj->slaveMode = I2C_TARGET_IDLE;
          obj->i2cTxRxBufferSize = 0;
          obj->slaveRxNbData = 0;
          NVIC_ClearPendingIRQ(obj->irq);
          NVIC_ClearPendingIRQ(obj->irqER);
          // Enable buffer interrupts only after an address match.
          obj->i2c->CTLR2 |= I2C_CTLR2_ITEVTEN | I2C_CTLR2_ITERREN;
          NVIC_EnableIRQ(obj->irq);
          NVIC_EnableIRQ(obj->irqER);
        }
#endif
        I2C_Cmd(obj->i2c, ENABLE);
        I2C_AcknowledgeConfig(obj->i2c, ENABLE);
      }
    }
  }
}

static inline uint32_t stop_counter(void)
{
#if defined(CH32V10x)
  return *(volatile uint32_t *)SYSTICK_CNTL;
#else
  return (uint32_t)SysTick->CNT;
#endif
}

// Disabling or resetting I2C while STOP is pending can strand the bus.
static bool wait_for_stop(i2c_t *obj)
{
  if (!(obj->i2c->CTLR1 & I2C_CTLR1_STOP))
    return true;

  // GetTick() needs interrupts. Accumulate raw SysTick counts across the
  // 1 ms reloads, with a finite poll budget even if SysTick is stopped.
#if defined(CH32V10x)
  uint32_t period = *(volatile uint32_t *)SYSTICK_CMPL + 1U;
#else
  uint32_t period = (uint32_t)SysTick->CMP + 1U;
#endif
  uint32_t previous = stop_counter();
  uint32_t remaining = period * I2C_TIMEOUT_TICK;
  uint32_t polls = (SystemCoreClock / 1000U) * I2C_TIMEOUT_TICK;
  while (obj->i2c->CTLR1 & I2C_CTLR1_STOP) {
    uint32_t current = stop_counter();
    uint32_t elapsed = current - previous;
    if (current < previous)
      elapsed += period;
    if (elapsed >= remaining || polls-- == 0)
      return false;
    remaining -= elapsed;
    previous = current;
  }
  return true;
}

/** @brief Disable callbacks and release only the peripheral we own. */
void i2c_deinit(i2c_t *obj)
{
  i2c_index_t index = i2c_index(obj->i2c);
  if (index == I2C_NUM || owners[index] != obj)
    return;
  if (obj->isMaster)
    wait_for_stop(obj); // Even on timeout, reset and relinquish the peripheral.
  NVIC_DisableIRQ(obj->irq);
  NVIC_DisableIRQ(obj->irqER);
  I2C_DeInit(obj->i2c);
  NVIC_ClearPendingIRQ(obj->irq);
  NVIC_ClearPendingIRQ(obj->irqER);
  obj->handle.Instance = NULL;
  obj->i2c = NULL;
  owners[index] = NULL;
}

/**
  * @brief  Setup transmission speed. I2C must be configured before.
  * @param  obj : pointer to i2c_t structure
  * @param  frequency : i2c transmission speed
  * @retval none
  */
void i2c_setTiming(i2c_t *obj, uint32_t frequency)
{
  if (!obj->i2c || !obj->isMaster || !wait_for_stop(obj))
    return;
  uint32_t f = i2c_getTiming(obj, frequency);

  I2C_Cmd(obj->i2c, DISABLE);
  obj->handle.Init.I2C_ClockSpeed = f;
  I2C_Init(obj->i2c, &(obj->handle.Init));
  I2C_Cmd(obj->i2c, ENABLE);

  I2C_AcknowledgeConfig(obj->i2c, ENABLE);
}

/**
  * @brief  Write bytes at a given address
  * @param  obj : pointer to i2c_t structure
  * @param  dev_address: specifies the address of the device.
  * @param  data: pointer to data to be write
  * @param  size: number of bytes to be write.
  * @retval read status
  */
i2c_status_e i2c_master_write(i2c_t *obj, uint8_t dev_address,
                              uint8_t *data, uint16_t size, uint8_t sendstop)
{
  if (!obj->i2c || !obj->isMaster)
    return I2C_ERROR;
  // MMOLE: Added support for I2C scanning using Wire.endTransmission() without sending data
  // Arduino examples: 
  //    i2c_scanner by Nick Gammon (broken link: http://arduino-info.wikispaces.com/LCD-Blue-I2C), 
  //    https://playground.arduino.cc/Main/I2cScanner/
  //    https://learn.adafruit.com/scanning-i2c-addresses/arduino
  // Inspiration from https://github.com/mockthebear/easy-ch32v003/tree/main/examples/i2c_scanner


  i2c_status_e  ret = I2C_OK;
  uint32_t tickstart = GetTick();
  {
    I2C_AcknowledgeConfig( obj->handle.Instance, ENABLE ); 
    while(I2C_GetFlagStatus(obj->handle.Instance, I2C_FLAG_BUSY) != RESET)  //wait for busy
    {
        if((GetTick()-tickstart) > I2C_TIMEOUT_TICK) 
        {
/**/
// MMOLE: To allow I2C scanning, when a start condition times out the bus needs to be released
          if(sendstop)  
            I2C_GenerateSTOP(obj->handle.Instance, ENABLE);
/**/
          return I2C_TIMEOUT;
        }
    }
    tickstart = GetTick();
    I2C_GenerateSTART(obj->handle.Instance, ENABLE);
    while(!I2C_CheckEvent(obj->handle.Instance, I2C_EVENT_MASTER_MODE_SELECT))
    {
        if((GetTick()-tickstart) > I2C_TIMEOUT_TICK) 
        {
/**/
// MMOLE: To allow I2C scanning, when a start condition times out the bus needs to be released
          if(sendstop)  
            I2C_GenerateSTOP(obj->handle.Instance, ENABLE);
/**/
          return I2C_TIMEOUT;
        }
    }
    tickstart = GetTick();
    I2C_Send7bitAddress(obj->handle.Instance, dev_address, I2C_Direction_Transmitter);
    while(!I2C_CheckEvent(obj->handle.Instance, I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED))//{}
    {
        if((GetTick()-tickstart) > I2C_TIMEOUT_TICK) 
        {
// MMOLE: To allow I2C scanning, timeout on an addresses should release the bus
          if(sendstop)  
            I2C_GenerateSTOP(obj->handle.Instance, ENABLE);
          return I2C_TIMEOUT;
        }
    }

// MMOLE: Support for I2C scanning: allow only sending the address (without actual data)
if(size)
{  
    while(size)
    {
        if( I2C_GetFlagStatus(obj->handle.Instance, I2C_FLAG_TXE) != RESET )
        {
            I2C_SendData(obj->handle.Instance, *data++);
            size--;
        }
    }

    tickstart = GetTick();
    while(!I2C_CheckEvent(obj->handle.Instance, I2C_EVENT_MASTER_BYTE_TRANSMITTED))
    {
        if((GetTick()-tickstart) > I2C_TIMEOUT_TICK) 
        {
          return I2C_TIMEOUT;
        }
    }
}   // if(size)

    if(sendstop)  
    {
      I2C_GenerateSTOP(obj->handle.Instance, ENABLE);
    }
  }
  return ret;
}

/**
  * @brief  Write bytes to master
  * @param  obj : pointer to i2c_t structure
  * @param  data: pointer to data to be write
  * @param  size: number of bytes to be write.
  * @retval status
  */
#if OPT_I2C_SLAVE
i2c_status_e i2c_slave_write_IT(i2c_t *obj, uint8_t *data, uint16_t size)
{
  (void)obj;
  (void)data;
  (void)size;
  return I2C_ERROR; // TODO: Check if this function can be removed
}
#endif // #if OPT_I2C_SLAVE

/**
  * @brief  read bytes in master mode at a given address
  * @param  obj : pointer to i2c_t structure
  * @param  dev_address: specifies the address of the device.
  * @param  data: pointer to data to be read
  * @param  size: number of bytes to be read.
  * @retval read status
  */
i2c_status_e i2c_master_read(i2c_t *obj, uint8_t dev_address, uint8_t *data, uint16_t size)
{
  if (!obj->i2c || !obj->isMaster)
    return I2C_ERROR;
  i2c_status_e ret = I2C_OK;
  uint32_t tickstart = GetTick();

  I2C_GenerateSTART( obj->handle.Instance, ENABLE );
  while( !I2C_CheckEvent( obj->handle.Instance, I2C_EVENT_MASTER_MODE_SELECT ) )
  {
      if((GetTick()-tickstart) > I2C_TIMEOUT_TICK) 
      {
          return I2C_TIMEOUT;
      }    
  }

	I2C_Send7bitAddress( obj->handle.Instance, dev_address, I2C_Direction_Receiver );
  while( !I2C_CheckEvent( obj->handle.Instance, I2C_EVENT_MASTER_RECEIVER_MODE_SELECTED ) )
  {
      if((GetTick()-tickstart) > I2C_TIMEOUT_TICK) 
      {
          return I2C_TIMEOUT;
      }
  }

  I2C_AcknowledgeConfig( obj->handle.Instance, ENABLE );  //MMOLE fix: every byte except last needs to ACK, also on repeated reads
  while(size)
  {
      if(size==1) I2C_AcknowledgeConfig( obj->handle.Instance, DISABLE );  //last data needn't to ACK
      while(I2C_GetFlagStatus( obj->handle.Instance, I2C_FLAG_RXNE ) ==  RESET)
      {
        // MMOLE: at occasion the CH32 would just hang while reading the response. Still unknown why. but adding a timeout may prevent this
        if((GetTick()-tickstart) > I2C_TIMEOUT_TICK) 
        {
            I2C_GenerateSTOP( obj->handle.Instance, ENABLE );
            return I2C_TIMEOUT;
        }
      }
      *data++ = I2C_ReceiveData( obj->handle.Instance );
      size--;
  }
  I2C_GenerateSTOP( obj->handle.Instance, ENABLE );
  return ret;
}


/**
  * @brief  Write bytes to master
  * @param  obj : pointer to i2c_t structure
  * @param  data: pointer to data to be write
  * @param  size: number of bytes to be write.
  * @retval status
  */
i2c_status_e i2c_slave_read(i2c_t *obj, uint8_t *data, uint16_t size)
{
#if OPT_I2C_SLAVE
  if (!obj->i2c || obj->isMaster)
    return I2C_ERROR;
  uint8_t i = 0;
  i2c_status_e ret = I2C_OK;
  uint32_t tickstart = GetTick();

  while(i<size)
  {
    if(I2C_GetFlagStatus(obj->handle.Instance, I2C_FLAG_RXNE) != RESET)
    {
      data[i] = I2C_ReceiveData(obj->handle.Instance);
      i++;
    }
    if( (GetTick() - tickstart) >= I2C_TIMEOUT_TICK) 
    {
      ret =  I2C_TIMEOUT;
      break;
    }

  }
  return ret;
#else
  (void)obj;
  (void)data;
  (void)size;
  return I2C_ERROR;
#endif // #if OPT_I2C_SLAVE
}





/**
  * @brief  Checks if target device is ready for communication
  * @param  obj : pointer to i2c_t structure
  * @param  devAddr: specifies the address of the device.
  * @param  trials : Number of trials.
  * @retval status
  */
i2c_status_e i2c_IsDeviceReady(i2c_t *obj, uint8_t devAddr, uint32_t trials)
{
  (void)obj;
  (void)devAddr;
  (void)trials;
  return I2C_ERROR; // TODO: Check if this function can be removed
}

/* Aim of the function is to get i2c_s pointer using hi2c pointer */
/* Highly inspired from magical linux kernel's "container_of" */
/* (which was not directly used since not compatible with IAR toolchain) */
i2c_t *get_i2c_obj(I2C_HandleTypeDef *hi2c)
{
  struct i2c_s *obj_s;
  i2c_t *obj;

  obj_s = (struct i2c_s *)((char *)hi2c - offsetof(struct i2c_s, handle));
  obj = (i2c_t *)((char *)obj_s - offsetof(i2c_t, i2c));

  return (obj);
}

/** @brief  sets function called before a slave read operation
  * @param  obj : pointer to i2c_t structure
  * @param  function: callback function to use
  * @retval None
  */
void i2c_attachSlaveRxEvent(i2c_t *obj, void (*function)(i2c_t *))
{
#if OPT_I2C_SLAVE
  // MMOLE 240320: this is where we attach the Wire.onReceiveService to our i2c object
  // The Wire.onReceiveService does the actual callback at the moment all data is receved.
  obj->i2c_onSlaveReceive=function;
#endif
}

/** @brief  sets function called before a slave write operation
  * @param  obj : pointer to i2c_t structure
  * @param  function: callback function to use
  * @retval None
  */
void i2c_attachSlaveTxEvent(i2c_t *obj, void (*function)(i2c_t *))
{
#if OPT_I2C_SLAVE
  // MMOLE 240320: this is where we attach the Wire.onRequestService to our i2c object
  // The Wire.onRequestService does the actual callback at the moment data needs to be transmitted.
  obj->i2c_onSlaveTransmit=function;
#endif
}



#if OPT_I2C_SLAVE && defined(I2C1_BASE)
void I2C1_EV_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void I2C1_EV_IRQHandler(void)
{
  i2c_target_event(owners[I2C1_INDEX]);
}

void I2C1_ER_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void I2C1_ER_IRQHandler(void)
{
  i2c_target_error(owners[I2C1_INDEX]);
}
#endif

#if OPT_I2C_SLAVE && defined(I2C2_BASE)
void I2C2_EV_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void I2C2_EV_IRQHandler(void)
{
  i2c_target_event(owners[I2C2_INDEX]);
}

void I2C2_ER_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void I2C2_ER_IRQHandler(void)
{
  i2c_target_error(owners[I2C2_INDEX]);
}
#endif

#ifdef __cplusplus
}
#endif

#endif // !WIRE_I3C


