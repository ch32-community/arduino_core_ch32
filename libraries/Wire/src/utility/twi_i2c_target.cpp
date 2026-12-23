// SPDX-FileCopyrightText: Copyright (c) 2026 Adafruit Industries
// SPDX-License-Identifier: BSD-3-Clause
#include "twi_i2c_target.h"
#include "Arduino.h"

#if defined(WIRE_I3C) && defined(CH32V4x7) && OPT_I2C_SLAVE

// I2C1 and I3C have separate owners. Wire1 uses remapped PB9/PB8; the
// default PB7/PB6 mapping would conflict with the Metro's Serial1 header.
static i2c_t *owner;

/** @brief Claim I2C1 for interrupt-driven, seven-bit target transfers. */
void i2c_target_init(i2c_t *obj, uint32_t ownAddress) {
  if (owner && owner != obj)
    return;
  if (obj->isMaster || obj->sda != PB_9 || obj->scl != PB_8 ||
      obj->NoStretchMode || ownAddress < (0x08 << 1) ||
      ownAddress > (0x77 << 1))
    return;
  if (obj->prepareRx)
    obj->prepareRx(obj);
  RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO | RCC_APB2Periph_GPIOB, ENABLE);
  RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C1, ENABLE);
  I2C_DeInit(I2C1);
  GPIO_PinRemapConfig(GPIO_Remap_I2C1, ENABLE);
  GPIO_InitTypeDef pins = {};
  pins.GPIO_Pin = GPIO_Pin_8 | GPIO_Pin_9;
  pins.GPIO_Mode = GPIO_Mode_AF_OD;
  pins.GPIO_Speed = GPIO_Speed_50MHz;
  GPIO_SetBits(GPIOB, pins.GPIO_Pin);
  GPIO_Init(GPIOB, &pins);

  I2C_InitTypeDef config = {};
  config.I2C_ClockSpeed = 100000;
  config.I2C_Mode = I2C_Mode_I2C;
  config.I2C_DutyCycle = I2C_DutyCycle_2;
  config.I2C_OwnAddress1 = ownAddress;
  config.I2C_Ack = I2C_Ack_Enable;
  config.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
  I2C_Init(I2C1, &config);
  I2C_Cmd(I2C1, DISABLE);
  I2C_GeneralCallCmd(I2C1, obj->generalCall ? ENABLE : DISABLE);
  obj->i2c = I2C1;
  obj->handle.Instance = I2C1;
  obj->i2cTxRxBufferSize = 0;
  obj->slaveRxNbData = 0;
  obj->slaveMode = I2C_TARGET_IDLE;
  obj->slaveTxIndex = 0;
  owner = obj;
  NVIC_ClearPendingIRQ(I2C1_EV_IRQn);
  NVIC_ClearPendingIRQ(I2C1_ER_IRQn);
  I2C_ITConfig(I2C1, I2C_IT_EVT | I2C_IT_ERR, ENABLE);
  NVIC_EnableIRQ(I2C1_EV_IRQn);
  NVIC_EnableIRQ(I2C1_ER_IRQn);
  I2C_Cmd(I2C1, ENABLE);
  // Disabling PE during setup clears ACK on this peripheral. Restore it only
  // after enabling the target, so the first address can be acknowledged.
  I2C_AcknowledgeConfig(I2C1, ENABLE);
}

/** @brief Stop interrupts and release only this instance's actual hardware. */
void i2c_target_deinit(i2c_t *obj) {
  if (owner != obj)
    return;
  NVIC_DisableIRQ(I2C1_EV_IRQn);
  NVIC_DisableIRQ(I2C1_ER_IRQn);
  I2C_DeInit(I2C1);
  NVIC_ClearPendingIRQ(I2C1_EV_IRQn);
  NVIC_ClearPendingIRQ(I2C1_ER_IRQn);
  pinMode(pinNametoDigitalPin(PB_9), INPUT);
  pinMode(pinNametoDigitalPin(PB_8), INPUT);
  RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C1, DISABLE);
  owner = nullptr;
  obj->handle.Instance = nullptr;
  obj->i2c = nullptr;
}

/** @brief Attach the Wire receive bridge before enabling interrupts. */
void i2c_attachSlaveRxEvent(i2c_t *obj, void (*function)(i2c_t *)) {
  obj->i2c_onSlaveReceive = function;
}

/** @brief Attach the Wire request bridge before enabling interrupts. */
void i2c_attachSlaveTxEvent(i2c_t *obj, void (*function)(i2c_t *)) {
  obj->i2c_onSlaveTransmit = function;
}

extern "C" void I2C1_EV_IRQHandler(void)
    __attribute__((interrupt("WCH-Interrupt-fast")));
extern "C" void I2C1_ER_IRQHandler(void)
    __attribute__((interrupt("WCH-Interrupt-fast")));

void I2C1_EV_IRQHandler(void) { i2c_target_event(owner); }
void I2C1_ER_IRQHandler(void) { i2c_target_error(owner); }
#endif

#if OPT_I2C_SLAVE
// A target only sends or receives at a time. Reuse its staging buffer after
// delivering the incoming write, including when the next address is a read.
/** @brief Finish a bounded receive before STOP or a repeated START. */
static void finishReceive(i2c_t *obj) {
  if (obj->slaveMode != I2C_TARGET_RECEIVING)
    return;
  obj->slaveMode = I2C_TARGET_IDLE;
  obj->slaveRxNbData = obj->i2cTxRxBufferSize;
  obj->i2cTxRxBufferSize = 0;
  if (obj->slaveRxNbData && obj->i2c_onSlaveReceive)
    obj->i2c_onSlaveReceive(obj);
}

/** @brief Append a bounded reply in onRequest without polling the controller.
 */
i2c_status_e i2c_slave_write(i2c_t *obj, uint8_t *data, uint16_t size) {
  if (obj->slaveMode != I2C_TARGET_FILLING_REPLY || (!data && size))
    return I2C_ERROR;
  if (size > I2C_TXRX_BUFFER_SIZE - obj->i2cTxRxBufferSize)
    return I2C_DATA_TOO_LONG;
  for (uint16_t i = 0; i < size; ++i)
    obj->i2cTxRxBuffer[obj->i2cTxRxBufferSize++] = data[i];
  return I2C_OK;
}

/** @brief End a read on NACK and recover from bus errors. */
void i2c_target_error(i2c_t *obj) {
  if (!obj || obj->isMaster)
    return;
  I2C_TypeDef *bus = obj->i2c;
  uint16_t mask = I2C_STAR1_AF | I2C_STAR1_BERR | I2C_STAR1_ARLO |
                  I2C_STAR1_OVR | I2C_STAR1_PECERR;
#ifdef I2C_STAR1_TIMEOUT
  mask |= I2C_STAR1_TIMEOUT;
#endif
#ifdef I2C_STAR1_SMBALERT
  mask |= I2C_STAR1_SMBALERT;
#endif
  uint16_t errors = bus->STAR1 & mask;
  if (!errors)
    return;
  // Error flags are cleared by writing zero (RM 18.12.6).
  bus->STAR1 = (uint16_t)~errors;
  obj->slaveMode = I2C_TARGET_IDLE;
  obj->i2cTxRxBufferSize = 0;
  bus->CTLR2 &= ~I2C_CTLR2_ITBUFEN;
  bus->CTLR1 |= I2C_CTLR1_ACK;
}

/** @brief Service a target on either native I2C peripheral. */
void i2c_target_event(i2c_t *obj) {
  if (!obj || obj->isMaster)
    return;
  // Event and error IRQs can both be pending after a short read followed by
  // another START. Do not let a late error IRQ cancel the new transaction.
  i2c_target_error(obj);
  I2C_TypeDef *bus = obj->i2c;
  uint16_t status = bus->STAR1;
  // Drain the data and shift registers even if the receive buffer is full.
  for (unsigned i = 0; i < 2 && (bus->STAR1 & I2C_STAR1_RXNE); ++i) {
    uint8_t data = bus->DATAR;
    if (obj->slaveMode == I2C_TARGET_RECEIVING &&
        obj->i2cTxRxBufferSize < I2C_TXRX_BUFFER_SIZE)
      obj->i2cTxRxBuffer[obj->i2cTxRxBufferSize++] = data;
  }
  if (status & I2C_STAR1_STOPF) {
    // Read STAR1 then write CTLR1 to clear STOPF before a pending address.
    (void)bus->STAR1;
    bus->CTLR1 |= I2C_CTLR1_PE | I2C_CTLR1_ACK;
    finishReceive(obj);
    obj->slaveMode = I2C_TARGET_IDLE;
    bus->CTLR2 &= ~I2C_CTLR2_ITBUFEN;
  }
  if (status & I2C_STAR1_ADDR) {
    // Deliver a register-selection write before invoking its read callback.
    finishReceive(obj);
    // Reading STAR1 then STAR2 clears ADDR and releases SCL.
    (void)bus->STAR1;
    uint16_t direction = bus->STAR2;
    obj->i2cTxRxBufferSize = 0;
    if (direction & I2C_STAR2_TRA) {
      obj->slaveTxIndex = 0;
      obj->slaveMode = I2C_TARGET_FILLING_REPLY;
      if (obj->i2c_onSlaveTransmit)
        obj->i2c_onSlaveTransmit(obj);
      obj->slaveMode = I2C_TARGET_TRANSMITTING;
    } else {
      obj->slaveMode = I2C_TARGET_RECEIVING;
    }
    bus->CTLR2 |= I2C_CTLR2_ITBUFEN;
  }
  if (obj->slaveMode == I2C_TARGET_TRANSMITTING &&
      (bus->STAR1 & I2C_STAR1_TXE)) {
    // Pad overreads without re-running onRequest or holding the clock.
    uint8_t data = 0xff;
    if (obj->slaveTxIndex < obj->i2cTxRxBufferSize)
      data = obj->i2cTxRxBuffer[obj->slaveTxIndex++];
    bus->DATAR = data;
  }
}
#else
// Keep the low-level API linkable in controller-only builds.
i2c_status_e i2c_slave_write(i2c_t *, uint8_t *, uint16_t) { return I2C_ERROR; }
#endif
