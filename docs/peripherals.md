# HCPU peripherals

The table lists HCPU support by family. Link only the libraries the application uses. The [peripheral tests](../tests/peripherals/main.c) exercise both families with the same C source.

## Driver coverage

The [component catalog](components.md#core-driver-framework-dma--peripherals) lists the Bazel targets. [Pinmux](pinmux.md) validates the selected pads against the exact package. Select the controller and configure its wiring separately. The drivers for the factory ID, random bytes and SD memory return `SF_ERR_BUSY` if another client has enabled the respective interrupt vector.

| Function | SF32LB52 HCPU | SF32LB57 HCPU | Interface and examples |
| --- | --- | --- | --- |
| Digital I/O | GPIO1 lines 0–44 | GPIO1 lines 0–57 | [Input, output and edge IRQ](drivers.md#gpio-lines-and-edge-interrupts) |
| I²C master | I²C1–4 | I²C1–4 | [Blocking and interrupt transfers at 100 or 400 kHz](drivers.md#open-a-bus), [SHT30](hardware-and-silicon.md#nano-sht30), [AW9523](../components/aw9523/) |
| SPI master | SPI1–2 | SPI1–2 | [Devices, chip select and DMA](drivers.md#open-a-bus-and-select-a-device) |
| UART | USART1–3 | USART1–3 | [8N1, inherited console, DMA TX and RX](../components/uart_driver/) |
| DMA | DMAC1 channels 1–8 | GPDMA1 channels 1–8 | [Channel grants and leases](drivers.md#reserve-a-pool), [Nano concurrent copies](../examples/nano_dma/) |
| Extended DMA | EXTDMA | — | [Word copies and fills](#extended-dma) |
| General timers and PWM | GPTIM1 on PCLK1, GPTIM2 at 24 MHz | GPTIM1 on PCLK1, GPTIM2 at 48 MHz | [PWM](#general-purpose-timers-and-pwm) and [input capture](capture.md) on four channels, or [quadrature](capture.md#quadrature-encoders) on CH1–2 |
| Advanced timers | ATIM1 | ATIM1–2 | [Repetition counter and primary PWM outputs](atim.md) |
| Basic timers | BTIM1–2 | BTIM1–2 | [32-bit counters and update interrupts](timekeeping.md#basic-timers) |
| Low-power timers | LPTIM1–2 | LPTIM1–2 | [LPCLK or PCLK2](timekeeping.md) |
| Calendar | RTC | RTC | [Date, time and daily alarm](timekeeping.md#rtc-calendar) |
| Analog inputs | GPADC IN0–6 and VBAT | GPADC IN0–10 and VBAT | [Single measurements and scans](analog.md) |
| Die temperature | TSEN | — | [Raw code and temperature](analog.md) |
| Speaker and microphone | AUDCODEC and AUDPRC | AUDCODEC and AUDPRC | [Mixed playback and shared recording](audio.md) at 8 to 48 kHz with an [equalizer](audio.md#equalizer) for the speaker, [`audio` example](../examples/audio/) |
| Digital microphone | PDM1 | PDM1–2 | [Mono and stereo capture](audio.md#pdm-microphone-capture) |
| I²S | I²S1 RX and TX | I²S1 RX, I²S2 RX and TX | [16-bit stereo PCM](audio.md) |
| Timer event counter | PTC1 | — | [Four independent counters, 14 timer events](ptc.md) |
| Programmable I/O | — | PTM1 | [Four cores with FIFOs and 16 channels](ptm.md), a compiler and an assembler |
| Watchdog | WDT1 | IWDT | [Reset mode and supervision scope](#watchdog) |
| Device ID | eFuse bank 0 | eFuse bank 0 | [16-byte factory ID](#device-id-and-random-bytes) |
| Random data | TRNG | TRNG | [Unaligned byte buffers](#device-id-and-random-bytes) |
| Checksums | CRC1 | CRC1 | [CRC-8, CRC-16 and CRC-32](#crc1) |
| SD memory | SDMMC1 | SDMMC1–2 | [Sector I/O and SF32LB57-LCD socket](#sd-memory-cards) |
| Compressed images | EZIP1 | EZIP1 | [Decoder and compressor for images and animations](ezip.md) |
| Display | LL only | LCDC1 | [Asynchronous Display and LVGL with CO5300 QSPI or HTM-H070A20 A01 DPI](display.md) |

### Other peripheral blocks

The [LL headers](../components/ll/) expose register operations for additional blocks. The following groups describe the interfaces available to a driver author. A header alone does not provide a complete controller driver, application API or board wiring.

| Group | Register interfaces |
| --- | --- |
| Time and power | AON, PMUC and RCC |
| Storage | MPI |
| System services | AES |

See the [storage and boot guide](flash-and-boot.md) for NOR images, [external memory](runtime-and-memory.md#external-psram-componentspsram) for SF32LB57-LCD PSRAM and the [Bluetooth LE components](components.md#bluetooth-le-stack) for the dual-core radio stack. USB, CAN, camera and graphics support depends on the selected SoC and board. An IRQ entry alone only names a vector.

## Extended DMA

The SF32LB52 HCPU has an independent memory transfer engine. [`//components/extdma`](../components/extdma/extdma.h) uses the `extdma` memory grant on internal SRAM and consumes no DMAC1 channel. Each nonempty range must be word aligned. Specify **bytes**, from 4 through 4,194,300 in multiples of four. Copy ranges must be disjoint. The destination must be writable.

1. Claim the engine with `sf_extdma_open(&engine)`. The driver resets the unit and rejects a second owner.
2. Use `sf_extdma_copy(engine, dst, src, bytes)` or `sf_extdma_fill(engine, dst, pattern, bytes)` for a bounded blocking operation. Fill repeats a native 32-bit value.
3. The corresponding `_async` variants take a callback and user pointer. Keep the source unchanged and the destination exclusive until `SF_DMA_DONE`, `SF_DMA_ERROR` or cancellation. Completion runs at interrupt priority 5. A pending transfer blocks close and new work.
4. Call `sf_extdma_cancel(engine)` to abort silently. Stop other users before `sf_extdma_close(engine)`. The [Nano example](../examples/nano_extdma/main.c) fills a buffer and verifies an asynchronous copy.

## Device ID and random bytes

The [Nano identity example](../examples/nano_identity/main.c) reads the chip ID and a random sample into separate debugger-visible buffers. It needs no pin routing. Both functions run in task context and return `SF_ERR_BUSY` on contention. Keep the clock and supply configuration stable throughout each operation.

- Link [`//components/efuse`](../components/efuse/efuse.h) and call `sf_efuse_read_uid(&uid)` with an `sf_chip_uid_t`. The 16 bytes in `uid.bytes` follow bank 0 in ascending address order. The driver issues only a read command and only updates the result on success. SF32LB52 uses PCLK1 up to 120 MHz and temporarily raises the HCPU supply trim for the read. It restores the previous timing and trim even on timeout.
- Link [`//components/rng`](../components/rng/rng.h) and call `sf_rng_fill(buffer, sizeof(buffer))`. Each nonempty call requests a new internal seed and reads up to 32 bytes from each generated block. A stalled operation returns `SF_ERR_TIMEOUT` and a lockup returns `SF_ERR_IO`. Discard the entire buffer on failure. The driver clears the prefix it filled. Register emulation checks the sequence and error handling. It cannot measure entropy.

## CRC1

Link [`//components/crc`](../components/crc/crc.h) and pass a byte buffer to `sf_crc_compute`. The driver packs little-endian words and handles the last one to three bytes without reading beyond the buffer. The result is a right-aligned `uint32_t`.

```c
#include "components/crc/crc.h"

sf_err_t check_frame(const void *bytes, size_t length, uint32_t *result)
{
    return sf_crc_compute(SF_CRC_32_ISO_HDLC, bytes, length, result);
}
```

| Algorithm | Check value for ASCII `123456789` | Empty buffer |
| --- | --- | --- |
| `SF_CRC_32_ISO_HDLC` | `0xcbf43926` | `0` |
| `SF_CRC_16_CCITT_FALSE` | `0x29b1` | `0xffff` |
| `SF_CRC_8_SMBUS` | `0xf4` | `0` |

Call from task context. The driver uses CRC1 exclusively for one calculation, and its clock is off between calls. Concurrent use returns `SF_ERR_BUSY`. A stalled peripheral returns `SF_ERR_TIMEOUT` and an overflow returns `SF_ERR_IO`. Only success changes the result.

## General-purpose timers and PWM

[`//components/timer`](../components/timer/timer.h) provides `&sf_gptim1` and `&sf_gptim2`. Each has its own 16-bit prescaler, counter and lock. Set `tick_hz` to an exact divisor of the timer source. The divider and `period_ticks` must both be in 1–65536. GPTIM1 uses PCLK1 and [follows a change of HCLK](clock.md#what-the-drivers-do). GPTIM2 uses a fixed 24 MHz on SF32LB52 and 48 MHz on SF32LB57.

`sf_timer_open` resets the timer and leaves the counter stopped. Start or restart it with `sf_timer_start`. Each start reloads the period. An active timer or a pending one-shot callback returns `SF_ERR_BUSY`. Deliver the event or explicitly stop the timer to discard it before restarting. Set `one_shot` for a single period. The optional `on_update(timer, user)` callback runs at IRQ priority 5. Keep it nonblocking and use task context for timer API calls. The driver supplies the GPTIM1 and GPTIM2 vectors. Read elapsed ticks within a period with `sf_timer_count`, stop counting with `sf_timer_stop` and release the timer with `sf_timer_close`. The owner closes only after other callers have stopped.

[`//components/timer:pwm`](../components/timer/pwm.h) uses the same handle. A periodic timer supplies a common frequency to channels 1–4. Use a period up to 65535 ticks for PWM so that the compare register can represent the full 0–100% range. Configure a channel with `sf_pwm_set(timer, channel, high_ticks)` while stopped. Changes to an active channel take effect at the next period boundary. `sf_pwm_disable` immediately disconnects one channel. Stopping the timer disables all outputs and retains channel settings for the next start.

Use [`//components/timer:capture`](capture.md) to latch a timestamp on a rising edge, falling edge or both. Choose the digital filter and edge divider per channel. Each timer runs in one mode at a time. Disable every PWM channel before configuring capture or vice versa. The [encoder interface](capture.md#quadrature-encoders) opens the entire controller with a separate handle.

Build [`nano_pwm`](../examples/nano_pwm/main.c) with `sdk.py build nano_pwm`. Observe GPTIM1 channel 1 on PA41 at 1 kHz. The example requests 25% duty for 500 ms and 75% for another 500 ms. It restores the pad before closing. The application owns this route and must keep the pad free of other clients such as the Nano I²C helper.

## Watchdog

[`//components/wdt`](../components/wdt/wdt.h) selects the HCPU watchdog in single-stage reset mode. `&sf_wdt_hcpu` selects WDT1 on SF32LB52. On SF32LB57 it selects **IWDT, whose expiry resets the entire chip**. The SF32LB57 WDT1 serves the ACPU and stays untouched. Use `sf_wdt_config_t.timeout_ticks` in the range 1–0xffffff. Select the reload value from the actual watchdog clock and the application's required deadline. The low-frequency clock and its tolerance depend on the board. One SF32LB57-LCD board measures 9.4 kHz.

1. Call `sf_wdt_open(&sf_wdt_hcpu, &config, &watchdog)` from task context. It stops a watchdog that still runs from before a CPU reset, configures the unit and leaves the counter stopped. It refuses a write-protected watchdog.
2. Call `sf_wdt_start(watchdog)` when the application can meet its deadline. Failure to refresh a running watchdog triggers a reset.
3. Call `sf_wdt_feed(watchdog)` after checking application progress. A feed before start returns `SF_ERR_INVALID_STATE`.
   `NVIC_SystemReset()` does not stop IWDT. The old timeout keeps running through the bootloader until the next image opens the watchdog, so it has to cover that start.
4. Quiesce users and call `sf_wdt_close(watchdog)` to stop and release the unit. If a command returns `SF_ERR_TIMEOUT`, synchronization is uncertain. Retain the handle, assume the watchdog may be running and check the result when retrying close.

The [Unicorn fixture](../tests/peripherals/peripherals_test.py) checks command synchronization, a watchdog that already runs, a stop timeout and retry. On SF32LB57-LCD, start, close, expiry and a reopen after `NVIC_SystemReset()` are tested. SF32LB52 is not tested on hardware. Verify the clock accuracy on your board.

## SD memory cards

Link `//components/sdcard` for native SD memory cards that respond to CMD8. Route CLK, CMD and DAT0, and supply power and pull-ups. Four-bit operation also needs DAT1 through DAT3. Open one controller from task context.

```c
const sf_sdcard_config_t config = {.clock_hz = 12000000, .bus_width = 1};
sf_sdcard_handle_t card;
sf_err_t err = sf_sdcard_open(&sf_sdmmc1, &config, &card);
if (err == SF_OK) {
    uint8_t sector[SF_SDCARD_SECTOR_SIZE];
    err = sf_sdcard_read(card, 0, sector, 1);
    sf_err_t closed = sf_sdcard_close(card);
    if (err == SF_OK) {
        err = closed;
    }
}
```

The host identifies cards at up to 400 kHz. The transfer ceiling is configurable from 400 kHz to 25 MHz. `sf_sdcard_info` reports the actual clock, which stays within the ceiling when [HCLK changes](clock.md#what-the-drivers-do), the 64-bit sector count, addressing mode and CSD write protection. Requests use 512-byte sectors on SDSC, SDHC and SDXC. The driver converts SDSC addresses to bytes. Each operation moves one block at a time and accepts unaligned buffers. Under an RTOS the task [sleeps while the card prepares or stores a block](drivers.md#synchronous-waits). The driver installs the SDMMC interrupt handlers. Concurrent access can return `SF_ERR_BUSY`. Keep the card inserted until close.

`sf_sdcard_write(card, first, data, count)` replaces raw sectors and waits for the card to finish programming each block. Check any socket write-protect switch separately. A transport failure can leave a completed prefix. Close and reopen before retrying. The API does not mount a filesystem or support SDIO functions, eMMC or UHS signaling.

The [SF32LB57-LCD example](../examples/sf32lb57_lcd_sdcard/main.c) links `//components/boards/sf32lb57-lcd:sdcard`. It pairs `sf32lb57_lcd_sdcard_open` with `sf32lb57_lcd_sdcard_close`, borrows PA08–PA10 for one-bit SDMMC1 at up to 12 MHz, and reports capacity and a CRC of sector zero without writing. The socket needs a powered card. [Emulation](../tests/sdcard/sdcard_test.py) covers writes, protection, missing cards and errors reported after the last data word. Check supply, signal integrity and controller timing on hardware.
