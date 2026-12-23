# CH32SDIO

Native SD memory-card access for CH32V407/467 at 100 or 200 MHz HCLK, with the
200 MHz initialization limitation described below.
Install **SdFat - Adafruit Fork 2.3.103 or newer**. `CH32SDIO` implements its
`FsBlockDeviceInterface`; mount an existing FAT/exFAT filesystem with
`FsVolume::begin(&card)` as shown in `ListFiles`.

The driver uses the remapped SDIO pins, matching the Adafruit Metro socket:

| Signal | Pin |
| --- | --- |
| CLK | PC12 |
| CMD | PD2 |
| D0 | PB14 |
| D1 | PB15 |
| D2 | PC10 |
| D3 | PC11 |

External card pull-ups are required. Card-detect is not part of this interface;
applications can read their board's switch separately. `begin()` uses four data
lines; `begin(false)` selects one-bit operation. Both modes reserve the pins
above and transfer data at 25 MHz after card initialization.

**100 MHz is recommended for card compatibility.** SDIO uses HCLK directly,
with an 8-bit divider: `SDIO_CK = HCLK / (CLKDIV + 2)`. The driver uses the
maximum divider during initialization: about 389 kHz at 100 MHz HCLK, or
778 kHz at 200 MHz HCLK. The 200 MHz setting exceeds the SD specification's
400 kHz initialization limit, so some cards may fail to initialize. `begin()`
attempts initialization at either setting and reports failures through
`error()`. If initialization fails at 200 MHz, select the Metro's **100 MHz**
clock option and rebuild. The driver does not change the CPU or bus clocks.

Use one instance and call it from ordinary foreground code with interrupts
enabled. Transfers poll the FIFO with hardware flow control, allowing USB
interrupts to run. Data and command CRC errors and timeouts are reported through
`error()`, with the corresponding register bits in `status()`. `lastCommand()`
and `response()` provide command diagnostics.

After a transfer fails, close all files and call `volume.end()`. Reinitialize
the card with the original bus width. Use `card.begin(false)` for one-bit mode
or `card.begin()` for four-bit mode. Successful reinitialization restores
card access.
If a write failed, the driver cannot tell which sectors in the failed burst
(up to 64 sectors, or 32 KiB) reached the card. Earlier bursts are not rolled
back. After remounting, verify the affected data before relying on it.

Single-sector transfers use CMD17/CMD24. For consecutive sectors, the driver
uses CMD18/CMD25 in bursts of up to 64 sectors (32 KiB) and ends each burst
with CMD12. Larger requests are split automatically. Each burst gets a
hardware timeout of 500 ms per sector. A separate 600 ms software timeout
restarts after each sector passes through the FIFO. For higher throughput,
read or write several KiB per SdFat call. The filesystem may split requests
at cluster boundaries.

Aligned buffers transfer directly through the FIFO. Unaligned buffers use
32 bytes of temporary stack space for each group of words. Both paths use
polling with hardware flow control and leave interrupts enabled.
SD/SDSC and SDHC/SDXC CSD formats are handled; SDUC, MMC, SDIO function cards,
and capacities requiring more than `UINT32_MAX` sectors are unsupported.
Other MCU families and HCLK settings return `Unsupported`.

This driver never formats the card. Close and sync files, then call
`volume.end()` before `card.end()` or removing power. Do not remove a card during
writes. The `ListFiles` example only reads the filesystem. Its `.none.test.only`
marker excludes it from the core's generic board matrix; compile it explicitly
for a CH32V407/467 board with the pin assignment and clock settings above.
