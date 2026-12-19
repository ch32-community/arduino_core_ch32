# GPIO initialization by package

CH32VM00X, CH32L10x, CH32V10x, CH32V4x7 and CH32X035 variants define
`WCH_MCU_CHIP_ID`. Their GPIO peripheral sources include the selected variant
header through `VARIANT_H` and select initialization with `#if` / `#elif`.
Only the selected package's register writes are compiled. A missing ID is a
compiler error unless `ENSURE_COMPATIBILITY` is defined. An ID without a supported
package branch also produces a compiler error, rather than skipping GPIO setup.

Select the board variant that matches the fitted MCU. The shared Metro header
selects its ID from the `CH32V407` or `CH32V467` build definition.

| Variant | `WCH_MCU_CHIP_ID` | GPIO behavior |
| --- | --- | --- |
| CH32L103C8T6 | `0x10310700U` | No GPIO changes; calibration reads are retained |
| CH32V103R8T6 | `0x2500410FU` | No GPIO changes |
| Metro CH32V407VET | `0x46700000U` | No GPIO changes |
| Metro CH32V467VET | `0x46730000U` | PE7 input pull-down |
| CH32X035G8U | `0x03560600U` | All pins input pull-up; SDI disabled |
| CH32X033F8P | `0x035A0600U` | All pins input pull-up; SDI disabled |

L10x and V10x retain the SDK's input pull-ups for unbonded pins on smaller
packages. V4x7 retains input pull-downs. Masked writes preserve other pins'
configuration and output latches, and use named `GPIO_Pin_*` constants.
See the [CH32VM00X notes](CH32VM00X/README.md) for that family's variants.

X035 intentionally preserves this repository's SDK behavior for all pins,
rather than adopting the unbonded-pin masks from newer SDK versions. Its direct
writes cover all three configuration registers and update the `CFGHR_tmpA`,
`CFGHR_tmpB` and `CFGHR_tmpC` shadows used by subsequent `GPIO_Init()` calls.
These changes do not enable startup calls that were previously commented out.

`ENSURE_COMPATIBILITY` retains each family's existing SDK implementation,
including runtime package detection where present.
