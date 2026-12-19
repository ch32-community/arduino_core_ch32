/*
  ArduinoBLE for the CH32V208: random numbers

  The stack's tmos_rand() is a linear congruential generator,
  s = (s + c) * 214013 + 2531011 (mod 2^32), starting from a constant, where c
  is what bleConfig_t.srandCB returns, else the RTC counter. Its pairing code
  uses the low 16 bits of each output, which form a 16-bit generator of their
  own: one nonce seen on the air gives away the following ones, and with them
  the passkey of LE Secure Connections passkey entry (each round's commitment
  reveals its passkey bit once the nonce is known; tested on a CH32V208W).

  This module is the source of entropy instead:

  - the jitter of the LSI against the system clock, measured by the LSI
    calibration counter: system clock cycles over two LSI periods, about 94 us
    per sample, spread over about 30 cycles (CH32V208W at 144 MHz); counted as
    2 bits per sample, conservatively. The reference manual describes an RNG
    for the whole CH32V20x family, but on a CH32V208W its clock enable
    (RCC_AHBPCENR bit 9) and clock source (RCC_CFGR2 bit 19) can't be set and
    its registers at 0x40023C00 read 0.
  - the samples are condensed into a 256-bit key with ChaCha20 used as a
    compression function, and expanded with ChaCha20, with fast key erasure:
    each block gives 8 words and the next key, so earlier outputs can't be
    computed from the state.
  - bleRandomSeed() is the stack's srandCB: every tmos_rand() output becomes
    (s + random) * a + b, i.e. random. The link layer may call it from an
    interrupt: it masks interrupts while it takes a word (a block, about
    20 us, every 8 words).
  - bleRandomBytes() collects fresh samples first (12 ms): private keys,
    passkeys.
*/

#if defined(CH32V20x_D8W)

#include <Arduino.h>
#include <string.h>

#include "local/BLEStackWch.h"

/* ChaCha20 block function (RFC 8439) */

#define ROTL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))
#define QUARTERROUND(a, b, c, d) \
  a += b; d ^= a; d = ROTL(d, 16); \
  c += d; b ^= c; b = ROTL(b, 12); \
  a += b; d ^= a; d = ROTL(d, 8);  \
  c += d; b ^= c; b = ROTL(b, 7)

static void bleChaCha(const uint32_t key[8], uint32_t counter, const uint32_t nonce[3], uint32_t out[16]) {
  uint32_t in[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574,
                     key[0], key[1], key[2], key[3], key[4], key[5], key[6], key[7],
                     counter, nonce[0], nonce[1], nonce[2]};
  uint32_t x[16];
  memcpy(x, in, sizeof(x));
  for (int i = 0; i < 10; i++) {
    QUARTERROUND(x[0], x[4], x[8], x[12]);
    QUARTERROUND(x[1], x[5], x[9], x[13]);
    QUARTERROUND(x[2], x[6], x[10], x[14]);
    QUARTERROUND(x[3], x[7], x[11], x[15]);
    QUARTERROUND(x[0], x[5], x[10], x[15]);
    QUARTERROUND(x[1], x[6], x[11], x[12]);
    QUARTERROUND(x[2], x[7], x[8], x[13]);
    QUARTERROUND(x[3], x[4], x[9], x[14]);
  }
  for (int i = 0; i < 16; i++) {
    out[i] = x[i] + in[i];
  }
  memset(x, 0, sizeof(x));
}

/* the generator */

static uint32_t bleRandomKey[8];
static uint32_t bleRandomWords[8];
static uint8_t bleRandomUsed = 8;

// interrupts off with QingKe's gintenr (0x800): the sketch runs in user mode
static inline uint32_t bleIrqOff(void) {
  uint32_t gintenr;
  __asm__ volatile("csrrc %0, 0x800, %1" : "=r"(gintenr) : "r"(0x88));
  return gintenr;
}

static inline void bleIrqRestore(uint32_t gintenr) {
  __asm__ volatile("csrs 0x800, %0" : : "r"(gintenr & 0x88));
}

static uint32_t bleRandomTake(void) {
  if (bleRandomUsed >= 8) {
    static const uint32_t zero[3] = {0, 0, 0};
    uint32_t block[16];
    bleChaCha(bleRandomKey, 0, zero, block);
    memcpy(bleRandomKey, block, 32);
    memcpy(bleRandomWords, block + 8, 32);
    memset(block, 0, sizeof(block));
    bleRandomUsed = 0;
  }
  uint32_t word = bleRandomWords[bleRandomUsed];
  bleRandomWords[bleRandomUsed++] = 0;
  return word;
}

// samples of the LSI calibration counter (the first two values are stale)
static void bleRandomSample(uint16_t *samples, int count) {
  bool lsiOff = RCC_GetFlagStatus(RCC_FLAG_LSIRDY) == RESET;  // with the LSE, or before the RTC runs
  if (lsiOff) {
    RCC_LSICmd(ENABLE);
    while (RCC_GetFlagStatus(RCC_FLAG_LSIRDY) == RESET) {
    }
  }
  uint8_t cfg = OSC->LSI32K_CAL_CFG, ctrl = OSC->LSI32K_CAL_CTRL;
  OSC->LSI32K_CAL_CFG = cfg & ~RB_OSC_CNT_VLU;
  for (int i = -2; i < count; i++) {
    OSC->LSI32K_CAL_CTRL &= ~RB_OSC_CAL_EN;
    OSC->LSI32K_CAL_CTRL |= RB_OSC_CAL_EN;
    OSC->LSI32K_CAL_STATR |= RB_OSC_CAL_IF_END;
    OSC->LSI32K_CAL_STATR |= RB_OSC_CAL_CNT_OV;
    while (!(OSC->LSI32K_CAL_STATR & RB_OSC_CAL_IF_END)) {
    }
    if (i >= 0) {
      samples[i] = OSC->LSI32K_CAL_STATR & RB_OSC_CAL_CNT;
    }
  }
  OSC->LSI32K_CAL_CFG = cfg;
  OSC->LSI32K_CAL_CTRL = ctrl;
  if (lsiOff) {
    RCC_LSICmd(DISABLE);
  }
}

// 128 samples, 2 bits each: 256 bits
#define ENTROPY_SAMPLES 128

// new samples into the key: a chain of ChaCha20 blocks, 12 bytes of input as
// the nonce of each, starting from the current key; the result is XORed into
// the key (which an interrupt may have moved on meanwhile)
static void bleRandomStir(void) {
  uint32_t input[ENTROPY_SAMPLES / 2 + 3 + 1];
  bleRandomSample((uint16_t *)input, ENTROPY_SAMPLES);
  memcpy(&input[ENTROPY_SAMPLES / 2], (const void *)0x1FFFF7E8, 12);  // unique ID: differs per chip
  input[ENTROPY_SAMPLES / 2 + 3] = SysTick->CNT;
  uint32_t key[8], block[16];
  uint32_t gintenr = bleIrqOff();
  memcpy(key, bleRandomKey, sizeof(key));
  bleIrqRestore(gintenr);
  for (unsigned int i = 0; i + 3 <= sizeof(input) / 4; i += 3) {
    bleChaCha(key, i, &input[i], block);
    memcpy(key, block, sizeof(key));
  }
  gintenr = bleIrqOff();
  for (int i = 0; i < 8; i++) {
    bleRandomKey[i] ^= key[i];
  }
  bleRandomUsed = 8;  // no words from before
  bleIrqRestore(gintenr);
  memset(input, 0, sizeof(input));
  memset(key, 0, sizeof(key));
  memset(block, 0, sizeof(block));
}

void bleRandomInit(void) {
  static bool seeded = false;
  if (!seeded) {
    bleRandomStir();
    bleRandomStir();  // 512 bits to start with
    seeded = true;
  }
}

uint32_t bleRandomSeed(void) {
  uint32_t gintenr = bleIrqOff();
  uint32_t word = bleRandomTake();
  bleIrqRestore(gintenr);
  return word;
}

void bleRandomBytes(uint8_t *dest, size_t size) {
  bleRandomStir();
  while (size > 0) {
    uint32_t word = bleRandomSeed();
    size_t n = size < 4 ? size : 4;
    memcpy(dest, &word, n);
    dest += n;
    size -= n;
  }
}

#endif
