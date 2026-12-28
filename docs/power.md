# Low power

[`//components/power`](../components/power/power.h) stops the HCPU clocks of SF32LB57 and SF32LB52 until a wake source fires. Sleep is an explicit application call. [Idle](runtime-and-memory.md#idle) never enters it, and an image that does not link the component keeps its clocks running.

> **Tested only in part.** On SF32LB57-LCD, single sleeps of 20 ms to 2 s wake by timeout in XIP mode at the 48 MHz handoff clock, on bare metal and FreeRTOS. On Mosaico, 900 sleeps of 20 ms in a row wake by timeout in XIP mode at 48 MHz and at 240 MHz, on bare metal. The other wake sources, PSRAM, sleep current and SF32LB52 are not tested on hardware. The register sequence follows the light-sleep handler of the vendor HAL. Complete the [checklist](#qualify-a-board) before an application depends on waking up.

---

## Qualify a board

Build `light_sleep` with `sdk.py build light_sleep`. Add `--target` for another board. The [example](../examples/light_sleep/main.c) measures LPCLK, sleeps once for 500 ms and exits. Read `lpclk_hz`, `sleep_sources` and `sleep_ms` in a debugger afterwards. Then check each item on the target.

1. The HCPU wakes at all. Start with `--mode sram`, then repeat in XIP mode.
2. `sleep_ms` matches an external time reference at both ends of the temperature range.
3. At least 10000 cycles pass in XIP mode at every HCLK setting in use. Compare a NOR checksum and a PSRAM pattern after each cycle.
4. The timeout, an RTC alarm and each GPIO line wake the HCPU. Find the shortest GPIO pulse that does so reliably.
5. The sleep current is lower than in idle, with every rail and pull resistor in its product state.
6. The watchdog margin covers the longest sleep, and every peer that shares the clocks recovers.

---

## Sleep and wake

Measure LPCLK first, as the example does. The board selects the low-frequency source, which can be an uncalibrated RC oscillator. One SF32LB57-LCD board measures 9.4 kHz. An error in `lpclk_hz` becomes an error in the timeout and in kernel time.

```c
const sf_power_sleep_config_t config = {
    .lpclk_hz = measured_hz,
    .timeout_ms = 1000,
    .sources = SF_POWER_WAKE_GPIO,
};
sf_power_wake_t wake;
sf_err_t err = sf_power_light_sleep(&config, &wake);
```

Call from a task with interrupts enabled and its stack in SRAM.

| Source | Preparation |
| --- | --- |
| Timeout | Always armed, 20 to 60000 ms. The call borrows LPTIM1. Loop for longer periods. |
| `SF_POWER_WAKE_RTC` | Arm an alarm with [`sf_rtc_set_alarm`](timekeeping.md#rtc-calendar). |
| `SF_POWER_WAKE_GPIO` | Arm one or more lines with [`sf_gpio_watch`](drivers.md#gpio-lines-and-edge-interrupts). Hold the level for several LPCLK periods. |

Pending driver callbacks run before the call returns. `wake.sources` reports every requested source that fired. Zero means that the processor woke without one. `wake.elapsed_ms` is measured with LPTIM1 and rounded down.

An interrupt that is served just before the clocks stop does not shorten the sleep. If its handler leaves work for the caller, [hold the clocks](#hold-the-clocks) in the handler and release them after the work.

| Result | Meaning |
| --- | --- |
| `SF_OK` | The HCPU left sleep and its previous clocks are running. |
| `SF_ERR_BUSY` | A hold, a pending interrupt or another LPTIM1 owner kept the HCPU awake. Retry later. |
| `SF_ERR_INVALID_STATE` | The caller is an ISR, masks interrupts, suspended the scheduler or has its stack outside SRAM. |
| `SF_ERR_TIMEOUT` | NOR or PSRAM stayed busy or HRC48 did not start, and the HCPU stayed awake. Without a running LPCLK, LPTIM1 does not respond either and remains claimed until reset. |

FreeRTOS and RTX5 receive the elapsed time, also after `SF_ERR_TIMEOUT`. Delays that expired during sleep end on return. On bare metal, SysTick has no owner between `sf_sleep_ms` calls.

FreeRTOS counts the time tick by tick before the call returns. After a 60 s sleep that takes at least 40 ms at 48 MHz, estimated from an emulated instruction count. Interrupt handlers run in between, tasks do not.

If HXT48 or a DLL does not restart, code in NOR is unreachable. The HCPU then requests a system reset.

---

## Hold the clocks

Hardware that works without its caller holds the clocks with [`//components/power:lock`](../components/power/lock.h). Holds nest. Both calls are safe in an ISR. A release without an acquire traps. A hold changes nothing else: WFI, kernel time and drivers ignore it.

```c
sf_power_acquire(); /* Before starting the hardware. */
sf_power_release(); /* From the completion interrupt or after stopping. */
```

SDK drivers do this themselves.

| Holder | Duration |
| --- | --- |
| Any call that operates a controller | The call |
| DMA channel, EXTDMA callback transfer, asynchronous I²C, UART DMA direction | Start to completion or cancellation |
| BTIM, GPTIM and ATIM, including PWM, capture and encoder | Open to close |
| LPTIM on PCLK2 | Open to close |
| LCDC1 in QSPI or DPI mode | Open to close |
| Bluetooth LE controller | Start to reset |

UART input outside a DMA transfer is lost during sleep. Hold the clocks while the application configures registers directly, runs its own LCPU image or expects a peer to transmit.

Treat a running [watchdog](peripherals.md#watchdog) as if it kept counting. Feed it before sleeping and choose a shorter sleep timeout.

---

## What sleep changes

The final sequence runs from SRAM in both boot modes, because DLL2 can clock the NOR that holds the application. It moves HCLK to HRC48, stops DLL1 and DLL2, selects light sleep and waits. After wakeup it waits for HXT48, restarts both DLLs and restores the previous HCLK source before it returns to NOR. NVIC enables, SysTick and AON wake enables return to their previous values.

Two settings remain after the first sleep, with the values that the vendor HAL applies at startup: the longest HXT48 ready delay and, on SF32LB57, `SYSCLK_SWLP` in `HPSYS_RCC.DBGR`.

The vendor guide describes the peripherals as stopped but powered in light sleep. The component therefore restores no SRAM, processor, peripheral or pad state beyond the registers above. A debugger loses the target during sleep.

Deep and standby sleep are not provided. Deep sleep moves the supply to a retention regulator whose factory trim and transition timing need separate qualification.
