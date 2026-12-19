/*
  ArduinoBLE for the CH32V208: UUID parsing
*/

#include "BLEUuid.h"

#include <string.h>

// Bluetooth Base UUID 00000000-0000-1000-8000-00805F9B34FB, little-endian
static const uint8_t BASE_UUID[16] = {
  0xFB, 0x34, 0x9B, 0x5F, 0x80, 0x00, 0x00, 0x80, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

static int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

BLEUuid::BLEUuid(const char *str) : _str(str), _length(0) {
  memset(_data, 0, sizeof(_data));
  if (str == NULL) {
    return;
  }

  // collect the hex digits (big-endian as written), skipping dashes
  uint8_t be[16];
  int nibbles = 0;
  for (const char *p = str; *p != '\0'; p++) {
    if (*p == '-') {
      continue;
    }
    int v = hexValue(*p);
    if (v < 0 || nibbles >= 32) {
      return;  // invalid character or too long
    }
    if ((nibbles & 1) == 0) {
      be[nibbles / 2] = v << 4;
    } else {
      be[nibbles / 2] |= v;
    }
    nibbles++;
  }

  int bytes = nibbles / 2;
  if (nibbles & 1) {
    return;
  }
  if (bytes == 2 || bytes == 16) {
    for (int i = 0; i < bytes; i++) {
      _data[i] = be[bytes - 1 - i];
    }
    _length = bytes;
  } else if (bytes == 4) {
    // 32-bit UUIDs don't exist in ATT: expand them with the Base UUID
    memcpy(_data, BASE_UUID, 16);
    for (int i = 0; i < 4; i++) {
      _data[12 + i] = be[3 - i];
    }
    _length = 16;
  }
}

void BLEUuid::toString(const uint8_t *data, uint8_t length, char str[37]) {
  static const char hex[] = "0123456789abcdef";
  int n = 0;
  if (length == 2) {
    for (int i = 1; i >= 0; i--) {
      str[n++] = hex[data[i] >> 4];
      str[n++] = hex[data[i] & 0x0f];
    }
  } else if (length == 16) {
    for (int i = 15; i >= 0; i--) {
      str[n++] = hex[data[i] >> 4];
      str[n++] = hex[data[i] & 0x0f];
      if (i == 12 || i == 10 || i == 8 || i == 6) {
        str[n++] = '-';
      }
    }
  }
  str[n] = '\0';
}

static void expandUuid(const uint8_t *data, uint8_t length, uint8_t out[16]) {
  if (length == 2) {
    memcpy(out, BASE_UUID, 16);
    out[12] = data[0];
    out[13] = data[1];
  } else {
    memcpy(out, data, 16);
  }
}

bool BLEUuid::equal(const uint8_t *a, uint8_t aLength, const uint8_t *b, uint8_t bLength) {
  if ((aLength != 2 && aLength != 16) || (bLength != 2 && bLength != 16)) {
    return false;
  }
  uint8_t ea[16], eb[16];
  expandUuid(a, aLength, ea);
  expandUuid(b, bLength, eb);
  return memcmp(ea, eb, 16) == 0;
}
