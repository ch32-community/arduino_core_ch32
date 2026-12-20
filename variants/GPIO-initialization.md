# GPIO initialization by package

Some families' SDK `SetSysClock()` calls `GPIO_IPD_Unused()` at startup to put
pins that the fitted package does not bond out into a defined input state. The
package is selected at runtime: `GPIO_IPD_Unused()` reads the chip ID from the
device's ID register and `switch`es on it. An ID that has no `case` reaches the
`default` branch, which does nothing, so GPIO setup is skipped rather than
reported as an error.

| Family | Called at startup | Selection |
| --- | --- | --- |
| CH32V4x7 | Yes | Chip ID read at runtime; unused pins input pull-down |
| CH32L10x | Yes | Chip ID read at runtime; unused pins input pull-up; also reads calibration values |
| CH32VM00X | Yes | Chip ID read at runtime; unused pins input pull-down; the family build define limits which `case`s are compiled |
| CH32V10x | No (call commented out) | Chip ID read at runtime if called |
| CH32X035 | No (call commented out) | No package check: all pins input pull-up, SWD disabled |

For CH32V4x7, the Metro boards' chip IDs select:

| Chip | Chip ID | GPIO behavior |
| --- | --- | --- |
| CH32V407VET | `0x46700000` | No GPIO changes |
| CH32V467VET | `0x46730000` | PE7 input pull-down |

See the [CH32VM00X notes](CH32VM00X/README.md) for that family's variants.
