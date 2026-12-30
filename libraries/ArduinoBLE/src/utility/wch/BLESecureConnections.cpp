/*
  ArduinoBLE on WCH's BLE stack: the cryptography of LE Secure Connections

  WCH's stack (libwchble V1.4) implements the LE Secure Connections pairing
  protocol, but leaves its cryptography to the application, registered with
  GAPBondMgr_EccInit(): the P-256 key pair and Diffie-Hellman key, and the
  AES-CMAC functions f4, f5, f6 and g2 (Bluetooth Core Spec Vol 3 Part H
  2.2.5-2.2.9). The interface is NimBLE's ble_sm_alg: all values are
  little-endian, as on the air, and 0 means success. The stack never calls g2:
  it has no numeric comparison, only Just Works and passkey entry.

  - P-256: micro-ecc v1.1 (utility/micro-ecc, BSD 2-clause). About 130 ms for
    the key pair and 130 ms for the DH key on a CH32V208 at 144 MHz.
  - AES-128: the AES block of the radio (LL_Encrypt()).
  - random numbers for the private key: BLERandom.cpp, with fresh entropy.
*/

#include "utility/wch/BLEChipWch.h"

#if defined(ARDUINOBLE_WCH)

#include <Arduino.h>
#include <string.h>

#include "utility/wch/BLEStackWch.h"
#include "utility/wch/micro-ecc/uECC.h"

/* AES-128 and AES-CMAC (RFC 4493), big-endian as in the spec */

// from the TMOS task, as the stack's own legacy pairing code calls it. Not with
// interrupts masked: LL_Encrypt() then never returns (CH32V208W).
static void bleAes(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]) {
  LL_Encrypt((uint8_t *)key, (uint8_t *)in, out);
}

static void bleCmacSubkey(uint8_t k[16]) {
  uint8_t carry = k[0] & 0x80;
  for (int i = 0; i < 15; i++) {
    k[i] = (uint8_t)((k[i] << 1) | (k[i + 1] >> 7));
  }
  k[15] = (uint8_t)((k[15] << 1) ^ (carry ? 0x87 : 0));
}

static void bleCmac(const uint8_t key[16], const uint8_t *message, size_t length, uint8_t mac[16]) {
  uint8_t k[16] = {0};
  bleAes(key, k, k);
  bleCmacSubkey(k);  // K1
  uint8_t x[16] = {0};
  while (length > 16) {
    for (int i = 0; i < 16; i++) {
      x[i] ^= message[i];
    }
    bleAes(key, x, x);
    message += 16;
    length -= 16;
  }
  // the last block: complete with K1, else padded with K2
  if (length < 16) {
    bleCmacSubkey(k);  // K2
  }
  for (size_t i = 0; i < 16; i++) {
    uint8_t m = i < length ? message[i] : (i == length ? 0x80 : 0);
    x[i] ^= m ^ k[i];
  }
  bleAes(key, x, mac);
}

static void bleSwap(uint8_t *dst, const uint8_t *src, size_t length) {
  for (size_t i = 0; i < length; i++) {
    dst[i] = src[length - 1 - i];
  }
}

/* random numbers: BLERandom.cpp */

static int bleEccRandom(uint8_t *dest, unsigned size) {
  bleRandomBytes(dest, size);
  return 1;
}

/* the callbacks of the stack */

// pub: X and Y, priv: the private key, little-endian each
static int bleEccKeyPair(uint8_t *pub, uint8_t *priv) {
  uint8_t publicKey[64], privateKey[32];
  if (!uECC_make_key(publicKey, privateKey, uECC_secp256r1())) {
    return -1;
  }
  bleSwap(pub, publicKey, 32);
  bleSwap(pub + 32, publicKey + 32, 32);
  bleSwap(priv, privateKey, 32);
  memset(privateKey, 0, sizeof(privateKey));
  return 0;
}

static int bleEccDhKey(uint8_t *peerX, uint8_t *peerY, uint8_t *ourPriv, uint8_t *dhKey) {
  uint8_t publicKey[64], privateKey[32], secret[32];
  bleSwap(publicKey, peerX, 32);
  bleSwap(publicKey + 32, peerY, 32);
  // a point not on the curve could reveal the private key (invalid curve attack)
  if (!uECC_valid_public_key(publicKey, uECC_secp256r1())) {
    return -1;
  }
  bleSwap(privateKey, ourPriv, 32);
  int ok = uECC_shared_secret(publicKey, privateKey, secret, uECC_secp256r1());
  memset(privateKey, 0, sizeof(privateKey));
  if (!ok) {
    return -1;
  }
  bleSwap(dhKey, secret, 32);
  memset(secret, 0, sizeof(secret));
  return 0;
}

// f4(U, V, X, Z) = AES-CMAC_X(U || V || Z)
static int bleEccF4(uint8_t *u, uint8_t *v, uint8_t *x, uint8_t z, uint8_t *out) {
  uint8_t m[65], key[16], mac[16];
  bleSwap(m, u, 32);
  bleSwap(m + 32, v, 32);
  m[64] = z;
  bleSwap(key, x, 16);
  bleCmac(key, m, sizeof(m), mac);
  bleSwap(out, mac, 16);
  return 0;
}

// g2(U, V, X, Y) = AES-CMAC_X(U || V || Y) mod 2^32, the 6-digit number: mod 10^6
static int bleEccG2(uint8_t *u, uint8_t *v, uint8_t *x, uint8_t *y, uint32_t *passkey) {
  uint8_t m[80], key[16], mac[16];
  bleSwap(m, u, 32);
  bleSwap(m + 32, v, 32);
  bleSwap(m + 64, y, 16);
  bleSwap(key, x, 16);
  bleCmac(key, m, sizeof(m), mac);
  uint32_t value = ((uint32_t)mac[12] << 24) | ((uint32_t)mac[13] << 16) | ((uint32_t)mac[14] << 8) | mac[15];
  *passkey = value % 1000000;
  return 0;
}

// f5(W, N1, N2, A1, A2): T = AES-CMAC_SALT(W), then
// AES-CMAC_T(Counter || "btle" || N1 || N2 || A1 || A2 || 256) with counter 0 for
// the MacKey, 1 for the LTK. A1, A2: type and address, 56 bits.
static int bleEccF5(uint8_t *w, uint8_t *n1, uint8_t *n2, uint8_t a1t, uint8_t *a1, uint8_t a2t, uint8_t *a2,
                    uint8_t *macKey, uint8_t *ltk) {
  static const uint8_t salt[16] = {0x6c, 0x88, 0x83, 0x91, 0xaa, 0xf5, 0xa5, 0x38,
                                   0x60, 0x37, 0x0b, 0xdb, 0x5a, 0x60, 0x83, 0xbe};
  uint8_t ws[32], t[16], mac[16];
  bleSwap(ws, w, 32);
  bleCmac(salt, ws, sizeof(ws), t);
  memset(ws, 0, sizeof(ws));
  uint8_t m[53];
  m[0] = 0;
  m[1] = 0x62;  // "btle"
  m[2] = 0x74;
  m[3] = 0x6c;
  m[4] = 0x65;
  bleSwap(m + 5, n1, 16);
  bleSwap(m + 21, n2, 16);
  m[37] = a1t;
  bleSwap(m + 38, a1, 6);
  m[44] = a2t;
  bleSwap(m + 45, a2, 6);
  m[51] = 0x01;  // length: 256 bits
  m[52] = 0x00;
  bleCmac(t, m, sizeof(m), mac);
  bleSwap(macKey, mac, 16);
  m[0] = 1;
  bleCmac(t, m, sizeof(m), mac);
  bleSwap(ltk, mac, 16);
  memset(t, 0, sizeof(t));
  memset(mac, 0, sizeof(mac));
  return 0;
}

// f6(W, N1, N2, R, IOcap, A1, A2) = AES-CMAC_W(N1 || N2 || R || IOcap || A1 || A2)
static int bleEccF6(uint8_t *w, uint8_t *n1, uint8_t *n2, uint8_t *r, uint8_t *ioCap, uint8_t a1t, uint8_t *a1,
                    uint8_t a2t, uint8_t *a2, uint8_t *check) {
  uint8_t m[65], key[16], mac[16];
  bleSwap(m, n1, 16);
  bleSwap(m + 16, n2, 16);
  bleSwap(m + 32, r, 16);
  bleSwap(m + 48, ioCap, 3);
  m[51] = a1t;
  bleSwap(m + 52, a1, 6);
  m[58] = a2t;
  bleSwap(m + 59, a2, 6);
  bleSwap(key, w, 16);
  bleCmac(key, m, sizeof(m), mac);
  bleSwap(check, mac, 16);
  return 0;
}

static gapEccCBs_t bleEccCallbacks = {
  bleEccKeyPair,
  bleEccDhKey,
  bleEccF4,
  bleEccG2,
  bleEccF5,
  bleEccF6,
};

void bleSecureConnectionsInit(void) {
  uECC_set_rng(bleEccRandom);
  GAPBondMgr_EccInit(&bleEccCallbacks);
}

#endif
