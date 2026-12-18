/*
  eeprom_selftest - automatic hardware test of the EEPROM library

  Upload, open the Serial Monitor at 115200 baud and wait. The sketch:
   1. tests the global EEPROM object (option bytes or code flash, depending on the chip):
      length, full write + commit + read back from flash, unchanged commit, single byte change,
      put()/get(), out of range access, erase
   2. on chips with code flash: tests a second, independent code flash area and checks that the
      two areas do not overwrite each other
   3. tests EEPROM_OptionBytes where it is not the default (see TEST_OPTION_BYTES below), or checks
      that it refuses to write on chips where it is disabled (CH32V10x/L10x)
   4. writes a pattern, resets the chip by software and checks the pattern after the reset
   5. prints "SELF-TEST RESULT: PASS" or "FAIL", and repeats that line every 10 seconds

  The result is stored in the EEPROM, so after a power cycle the sketch prints it again
  instead of rerunning the tests (which also shows the data survived the power cycle).
  Send 'r' to run the tests again.

  WARNING: this sketch overwrites the contents of the EEPROM.
  On chips whose default storage is the option bytes (CH32V00x/VM00X/X035), every commit
  also rewrites the chip's read protection and configuration bytes.
*/
#include <EEPROM.h>

// Set to 1 to also test EEPROM_OptionBytes on CH32V20x/V30x/V4x7, where it is not the default.
// Each commit rewrites the chip's read protection and configuration bytes: keep a WCH-Link at hand.
#define TEST_OPTION_BYTES 0

#if defined(CH32VM00X) || defined(CH32X035)
const size_t EXPECTED_LENGTH = 122;
#elif defined(EEPROM_HAS_CODE_FLASH)
const size_t EXPECTED_LENGTH = 1024;
#else
const size_t EXPECTED_LENGTH = 26;
#endif

#if defined(EEPROM_HAS_CODE_FLASH)
// 2 KB, 4 KB below the end of flash: clear of the global EEPROM on every chip
EEPROMStore<EEPROM_CodeFlash<2048, 4096>> area2;
#endif

#if defined(EEPROM_HAS_CODE_FLASH) && defined(EEPROM_HAS_OPTION_BYTES) && TEST_OPTION_BYTES
EEPROMStore<EEPROM_OptionBytes> optionBytes;
#if defined(CH32V20x) || defined(CH32V30x)
const size_t EXPECTED_OB_LENGTH = 58;
#else
const size_t EXPECTED_OB_LENGTH = 26;
#endif
#elif !defined(EEPROM_HAS_OPTION_BYTES)
EEPROMStore<EEPROM_OptionBytes> optionBytes;    // must refuse to work on this chip
#endif

// Marker kept at the start of the global EEPROM across the software reset and after the test
const uint8_t MAGIC[4] = { 'E', 'T', 'S', 'T' };
enum { PHASE_AFTER_RESET = 1, PHASE_DONE = 2 };
enum { M_PHASE = 4, M_PASSED = 5, M_FAILED = 6, M_SEED = 7, M_PATTERN = 8 };

uint8_t passed = 0, failed = 0;

void finish();

/*
  Reset token: tells the software reset of the reset test apart from any other reset.
  (The software reset flag in RCC cannot be used: uploaders such as the WCH-Link also reset the chip
  that way.) The startup code only initializes .data and .bss, so two words at the top of the heap
  area, which this sketch does not use, keep their value over a reset but not over a power cycle.
*/
extern "C" char _ebss[], _heap_end[];     // from Link.ld
const uint32_t TOKEN = 0x5E1F7E57UL;

volatile uint32_t *resetToken()
{
  uint32_t addr = ((uint32_t)_heap_end - 8) & ~(uint32_t)3;
  return addr >= (uint32_t)_ebss ? (volatile uint32_t *)addr : nullptr;
}

void setResetToken()
{
  volatile uint32_t *t = resetToken();
  if (t) {
    t[0] = TOKEN;
    t[1] = ~TOKEN;
  }
}

// True if this boot follows the reset test's software reset; clears the token
bool takeResetToken()
{
  volatile uint32_t *t = resetToken();
  if (!t)
    return false;
  bool ours = t[0] == TOKEN && t[1] == ~TOKEN;
  t[0] = t[1] = 0;
  return ours;
}

void check(bool ok, const char *what)
{
  Serial.print(ok ? "  [PASS] " : "  [FAIL] ");
  Serial.println(what);
  if (ok) passed++; else failed++;
}

uint8_t pattern(size_t i, uint8_t seed)
{
  return (uint8_t)(i * 31 + seed * 7 + (i >> 8));
}

// The 16 configuration bytes at the start of the option byte area (RDPR, USER, Data0/1, WRPR)
void readConfigBytes(uint8_t cfg[16])
{
  memcpy(cfg, (const void *)OB_BASE, 16);
}

// RDPR/USER and WRPR must never change; Data0/Data1 (bytes 4..7) are EEPROM data on option byte chips
bool configBytesKept(const uint8_t before[16])
{
  uint8_t now[16];
  readConfigBytes(now);
  return memcmp(before, now, 4) == 0 && memcmp(before + 8, now + 8, 8) == 0;
}

template<class Store>
bool matchesPattern(Store &s, size_t from, size_t to, uint8_t seed)
{
  for (size_t i = from; i < to; i++)
    if (s.read(i) != pattern(i, seed))
      return false;
  return true;
}

void printHex(uint32_t v, uint8_t digits)
{
  for (int8_t sh = (digits - 1) * 4; sh >= 0; sh -= 4)
    Serial.print("0123456789ABCDEF"[(v >> sh) & 0xF]);
}

// A second object of the same type, freshly loaded from flash. Checking it shows what really is in
// flash; end()/begin() on the tested object itself would first commit its unsaved changes again.
template<class Store>
Store &inFlash(Store &)
{
  static Store fresh;
  fresh.end();      // never has unsaved changes, so this does not write
  fresh.begin();
  return fresh;
}

// Raw option byte half-word of byte i, to see what the hardware stored
template<class Store>
void printRaw(Store &, size_t) {}

void printRaw(EEPROMStore<EEPROM_OptionBytes> &, size_t i)
{
  const size_t hw = i < 2 ? 2 + i : 6 + i;   // Data0/Data1, then the data area from half-word 8
  Serial.print(", raw half-word ");
  printHex(((const volatile uint16_t *)OB_BASE)[hw], 4);
}

// True if flash holds what the object holds in RAM; prints the first differences
template<class Store>
bool flashMatches(Store &s)
{
  Store &f = inFlash(s);
  size_t differ = 0;
  for (size_t i = 0; i < s.length(); i++) {
    if (f.read(i) == s.read(i))
      continue;
    if (differ++ < 6) {
      Serial.print("    byte ");
      Serial.print(i);
      Serial.print(": expected ");
      printHex(s.read(i), 2);
      Serial.print(", flash ");
      printHex(f.read(i), 2);
      printRaw(f, i);
      Serial.println();
    }
  }
  if (differ > 6) {
    Serial.print("    ... ");
    Serial.print(differ);
    Serial.println(" bytes differ in total");
  }
  return differ == 0 && f.length() == s.length();
}

template<class Store>
void testStore(Store &s, const char *name, size_t expectedLength)
{
  uint8_t cfg[16];
  readConfigBytes(cfg);

  Serial.println();
  Serial.print("== ");
  Serial.println(name);
  s.begin();
  Serial.print("  length() = ");
  Serial.print(s.length());
  Serial.print(", expected ");
  Serial.println(expectedLength);
  check(s.length() == expectedLength, "length() is as expected");
  if (s.length() == 0)
    return;

  const size_t n = s.length();
  const uint8_t seed = s.read(0) + 1;     // different data on every run, so flash really changes

  // Full write; print text right before the commit to show the UART is not garbled
  for (size_t i = 0; i < n; i++)
    s.write(i, pattern(i, seed));
  Serial.print("  UART check, must be readable: The quick brown fox jumps over the lazy dog 0123456789");
  uint32_t t0 = micros();
  bool ok = s.commit();
  uint32_t dt = micros() - t0;
  Serial.println(" <-");
  Serial.print("  commit() took ");
  Serial.print(dt);
  Serial.print(" us");
#if defined(CH32V20x) || defined(CH32V30x)
  if (SystemCoreClock > 120000000UL)
    Serial.print(" (too low: micros() misses ticks while interrupts are off above 120 MHz)");
#endif
  Serial.println();
  check(ok, "commit() of a full pattern returns true");
  check(flashMatches(s), "full pattern read back from flash");

  check(s.commit(), "commit() without changes returns true");

  // One byte in the last page: the other pages must be kept
  s.write(n - 1, pattern(n - 1, seed) ^ 0x5A);
  check(s.commit(), "commit() of a single changed byte returns true");
  check(flashMatches(s), "single byte changed, all other bytes kept");

  // put()/get() of a multi-byte value
  const uint32_t value = 0xC0FFEE00UL | seed;
  s.put(4, value);
  check(s.commit(), "commit() after put() returns true");
  uint32_t got = 0;
  inFlash(s).get(4, got);
  check(got == value, "get() returns the value stored with put()");

  // Out of range access must be ignored
  s.write(n, 0x12);
  check(s.read(n) == 0 && s.read(-1) == 0, "out of range read()/write() are ignored");

  // Erase
  s.erase();
  check(s.commit(), "commit() after erase() returns true");
  check(flashMatches(s), "all bytes read 0xFF after erase()");

  check(configBytesKept(cfg), "read protection, user and write protection option bytes unchanged");
}

void printInfo()
{
  Serial.println();
  Serial.println("===== EEPROM self-test =====");
  Serial.print("Series: ");
#if defined(CH32V00x)
  Serial.print("CH32V00x");
#elif defined(CH32VM00X)
  Serial.print("CH32VM00X");
#elif defined(CH32X035)
  Serial.print("CH32X035");
#elif defined(CH32V10x)
  Serial.print("CH32V10x");
#elif defined(CH32L10x)
  Serial.print("CH32L10x");
#elif defined(CH32V20x)
  Serial.print("CH32V20x");
#elif defined(CH32V30x)
  Serial.print("CH32V30x");
#elif defined(CH32V4x7)
  Serial.print("CH32V4x7");
#else
  Serial.print("unknown");
#endif
  Serial.print(", SystemCoreClock ");
  Serial.print(SystemCoreClock / 1000000UL);
  Serial.println(" MHz");
  Serial.print("Global EEPROM: ");
#if defined(EEPROM_HAS_CODE_FLASH)
  Serial.print("code flash, erase page ");
  Serial.print(EEPROM_FLASH_ERASE_PAGE);
  Serial.println(" bytes");
#else
  Serial.println("option bytes");
#endif
#if defined(CH32V20x) || defined(CH32V30x)
  if (SystemCoreClock > 120000000UL)
    Serial.println("Above 120 MHz: HCLK is halved during flash writes");
#endif
}

void printResult()
{
  Serial.print("SELF-TEST RESULT: ");
  Serial.print(failed == 0 ? "PASS" : "FAIL");
  Serial.print(" (");
  Serial.print(passed);
  Serial.print(" passed, ");
  Serial.print(failed);
  Serial.println(" failed)");
}

bool hasMagic()
{
  for (size_t i = 0; i < sizeof(MAGIC); i++)
    if (EEPROM.read(i) != MAGIC[i])
      return false;
  return true;
}

void writeMarker(uint8_t phase, uint8_t seed)
{
  for (size_t i = 0; i < sizeof(MAGIC); i++)
    EEPROM.write(i, MAGIC[i]);
  EEPROM.write(M_PHASE, phase);
  EEPROM.write(M_PASSED, passed);
  EEPROM.write(M_FAILED, failed);
  EEPROM.write(M_SEED, seed);
}

void runTests()
{
  printInfo();
  EEPROM.end();     // testStore() begins it again

  testStore(EEPROM, "Global EEPROM", EXPECTED_LENGTH);

#if defined(EEPROM_HAS_CODE_FLASH)
  testStore(area2, "Second code flash area EEPROM_CodeFlash<2048, 4096>", 2048);

  // The two areas must not overwrite each other
  Serial.println();
  Serial.println("== Code flash areas are independent");
  for (size_t i = 0; i < EEPROM.length(); i++)
    EEPROM.write(i, pattern(i, 11));
  bool ok = EEPROM.commit();
  for (size_t i = 0; i < area2.length(); i++)
    area2.write(i, pattern(i, 22));
  ok = area2.commit() && ok;
  check(ok && matchesPattern(inFlash(EEPROM), 0, EEPROM.length(), 11)
           && matchesPattern(inFlash(area2), 0, area2.length(), 22),
        "writing one area leaves the other intact");
  area2.erase();
  area2.commit();
#endif

#if defined(EEPROM_HAS_CODE_FLASH) && defined(EEPROM_HAS_OPTION_BYTES) && TEST_OPTION_BYTES
  testStore(optionBytes, "Option bytes EEPROM_OptionBytes", EXPECTED_OB_LENGTH);
#elif defined(EEPROM_HAS_CODE_FLASH) && defined(EEPROM_HAS_OPTION_BYTES)
  Serial.println();
  Serial.println("== Option bytes: skipped (set TEST_OPTION_BYTES to 1 to test them)");
#elif !defined(EEPROM_HAS_OPTION_BYTES)
  Serial.println();
  Serial.println("== Option bytes are disabled on this chip");
  {
    uint8_t before[64], after[64];
    memcpy(before, (const void *)OB_BASE, sizeof(before));
    optionBytes.begin();
    check(optionBytes.length() == 0, "EEPROM_OptionBytes length() is 0");
    optionBytes.erase();
    check(!optionBytes.commit(), "EEPROM_OptionBytes commit() returns false");
    memcpy(after, (const void *)OB_BASE, sizeof(after));
    check(memcmp(before, after, sizeof(before)) == 0, "option byte area not written");
  }
#endif

  // Reset test: write a pattern plus the marker, reset, check it in setup() after the reset
  Serial.println();
  Serial.println("== Data survives a reset");
  EEPROM.begin();
  if (EEPROM.length() <= M_PATTERN) {
    check(false, "global EEPROM usable for the reset test");
    finish();
    return;
  }
  const uint8_t seed = EEPROM.read(0) + 3;
  for (size_t i = M_PATTERN; i < EEPROM.length(); i++)
    EEPROM.write(i, pattern(i, seed));
  writeMarker(PHASE_AFTER_RESET, seed);
  if (!EEPROM.commit()) {
    check(false, "commit() before reset returns true");
    finish();
    return;
  }
  Serial.println("  Resetting the chip...");
  Serial.flush();
  delay(50);
  setResetToken();      // so setup() can tell this reset from an upload, reset button or power-on
  NVIC_SystemReset();
}

// Store the result, so it is printed again after a power cycle
void finish()
{
  writeMarker(PHASE_DONE, 0);
  if (!EEPROM.commit())
    Serial.println("  (could not store the result)");
  Serial.println();
  printResult();
  Serial.println("Power cycle the board: it should print the stored result again. Send 'r' to run the tests again.");
}

void setup()
{
  Serial.begin(115200);
  delay(2000);      // time to open the Serial Monitor

  // Was this the software reset of the reset test? Then the marker must be there:
  // never rerun the tests (and reset again) if it was lost.
  const bool afterTestReset = takeResetToken();

  EEPROM.begin();
  const bool markerAfterReset = EEPROM.length() > M_PATTERN && hasMagic() && EEPROM.read(M_PHASE) == PHASE_AFTER_RESET;
  if (afterTestReset && !markerAfterReset) {
    printInfo();
    Serial.println("(continued after the software reset)");
    check(false, "test marker written before the reset is intact");
    printResult();
    Serial.println("The results of the tests before the reset were lost. Send 'r' to run the tests again.");
  } else if (markerAfterReset) {
    passed = EEPROM.read(M_PASSED);
    failed = EEPROM.read(M_FAILED);
    const uint8_t seed = EEPROM.read(M_SEED);
    printInfo();
    Serial.println("(continued after the software reset)");
    check(matchesPattern(EEPROM, M_PATTERN, EEPROM.length(), seed), "pattern written before the reset is intact");
    finish();
  } else if (EEPROM.length() > M_PATTERN && hasMagic() && EEPROM.read(M_PHASE) == PHASE_DONE) {
    passed = EEPROM.read(M_PASSED);
    failed = EEPROM.read(M_FAILED);
    printInfo();
    Serial.println("Stored result of the previous run (it survived the reset/power cycle):");
    printResult();
    Serial.println("Send 'r' to run the tests again.");
  } else {
    runTests();
  }
}

void loop()
{
  static uint32_t lastPrint = 0;
  if (millis() - lastPrint >= 10000UL) {
    lastPrint = millis();
    printResult();
  }
  if (Serial.read() == 'r') {
    passed = failed = 0;
    runTests();
  }
}
