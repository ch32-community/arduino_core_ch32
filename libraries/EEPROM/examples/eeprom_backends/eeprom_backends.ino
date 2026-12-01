/*
  eeprom_backends - choose where the emulated EEPROM is stored

  The global EEPROM object uses the default storage of the chip:
   - CH32V20x/V30x: the last 1 KB of code flash
   - other chips:   the user option bytes
  A sketch can declare its own EEPROMStore<Backend> objects to pick another location or size:
   - EEPROMStore<EEPROM_OptionBytes>                     option bytes (not on CH32V10x/L10x), survives re-uploads,
                                                         but every commit also rewrites the chip's
                                                         protection and configuration bytes
   - EEPROMStore<EEPROM_CodeFlash<Size, OffsetFromEnd>>  Size bytes, OffsetFromEnd bytes below the
                                                         end of code flash (CH32V20x/V30x only)
  Two objects using the same backend share the same storage.

  This sketch only writes to flash when asked to over Serial:
    'o'  increment a counter in the option bytes and commit
    'f'  increment a counter in a 2 KB code flash area and commit (CH32V20x/V30x)
    'p'  print the counters
  Reset or power cycle the board to check that the values are kept.
*/
#include <EEPROM.h>

EEPROMStore<EEPROM_OptionBytes> settings;

#if defined(EEPROM_HAS_CODE_FLASH)
// 2 KB directly below the 1 KB that the global EEPROM object uses at the end of code flash
EEPROMStore<EEPROM_CodeFlash<2048, 1024>> logbook;
#endif

// Increments the 32-bit counter at address 0 of the given store and commits it
template<class Store>
void incrementCounter(Store &store, const char *name)
{
  uint32_t count = 0;
  store.get(0, count);
  if (count == 0xFFFFFFFF)    // erased flash
    count = 0;
  count++;
  store.put(0, count);
  Serial.print(name);
  Serial.print(": counter ");
  Serial.print(count);
  Serial.println(store.commit() ? ", commit OK" : ", commit FAILED");
}

template<class Store>
void printCounter(Store &store, const char *name)
{
  uint32_t count = 0;
  store.get(0, count);
  Serial.print(name);
  Serial.print(": ");
  Serial.print(store.length());
  Serial.print(" bytes, counter ");
  Serial.println(count == 0xFFFFFFFF ? 0 : count);
}

void printAll()
{
  printCounter(settings, "Option bytes");
#if defined(EEPROM_HAS_CODE_FLASH)
  printCounter(logbook, "Code flash  ");
#endif
}

void setup()
{
  Serial.begin(115200);
  delay(1000);

  settings.begin();
#if defined(EEPROM_HAS_CODE_FLASH)
  logbook.begin();      // length() stays 0 if the sketch is too large for this area
#endif

  printAll();
  Serial.println("Send 'o' (option bytes), 'f' (code flash) or 'p' (print)");
}

void loop()
{
  switch (Serial.read()) {
    case 'o':
      incrementCounter(settings, "Option bytes");
      break;
#if defined(EEPROM_HAS_CODE_FLASH)
    case 'f':
      incrementCounter(logbook, "Code flash  ");
      break;
#endif
    case 'p':
      printAll();
      break;
  }
}
