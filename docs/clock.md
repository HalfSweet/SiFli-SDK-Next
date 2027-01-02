# Clocks

[`//components/clock`](../components/clock/clock.h) reads the clocks of the HCPU and changes HCLK at run time. The driver is C code with one table of supported rates per chip. Boards and products have no clock settings.

An application starts at the 48 MHz handoff clock. It selects another rate in C, usually at the start of `sf_app_main()`:

```c
#include "components/clock/clock.h"

int sf_app_main(void)
{
    sf_err_t err = sf_clock_set_hclk(240000000);
    if (err != SF_OK) {
        return err;
    }
    /* ... */
}
```

Add `@sifli_sdk//components/clock` to the `deps` of the library. Every firmware image contains the implementation, and the linker drops the parts that it does not use.

## Read a clock

`sf_clock_get_hz(id)` returns the present rate from the clock registers, in any context.

| ID | Users |
| --- | --- |
| `SF_CLOCK_SYS` | LCDC |
| `SF_CLOCK_HCLK` | CPU, SysTick, DMA, SDMMC |
| `SF_CLOCK_PCLK1` | GPTIM1, BTIM1, ATIM, GPADC and TSEN on SF32LB52 |
| `SF_CLOCK_PCLK2` | LPTIM with `SF_LPTIM_PCLK2` |
| `SF_CLOCK_PERI` | UART, SPI and I²C. 48 MHz from the crystal at any HCLK |
| `SF_CLOCK_DLL2` | Boot NOR and PSRAM. `0` while it is off |
| `SF_CLOCK_DLL3` | Auxiliary DLL on SF32LB58x (MPI3/MPI4/LCDC). `0` while it is off |

GPTIM2 and BTIM2 have a fixed clock on SF32LB52 (24 MHz) and SF32LB57 (48 MHz); on SF32LB58 both GPTIM1/2 and BTIM1/2 follow `SF_CLOCK_PCLK1`. `SystemCoreClock` and FreeRTOS's `configCPU_CLOCK_HZ` read `SF_CLOCK_HCLK`.

## Change HCLK

`sf_clock_set_hclk(hz)` runs in task context. SF32LB52 and SF32LB57 support the same rates:

| HCLK | Source | PCLK1 | PCLK2 | Supply |
| --- | --- | --- | --- | --- |
| 12, 24, 48 MHz | Crystal | HCLK | HCLK / 16 | S0 |
| 72, 96, 120, 144 MHz | DLL1 | HCLK / 2 | HCLK / 64 | S0 |
| 168, 192, 216, 240 MHz | DLL1 | HCLK / 2 | HCLK / 64 | S1 |

SF32LB58 supports the same 12–240 MHz HCLK points on a fixed HPSYS LDO rail (`PCLK1 = HCLK / 2` at 72–120 MHz, `HCLK / 4` at 144–240 MHz; `PCLK2 = HCLK / 16` on HXT48 and `HCLK / 32` on DLL1).

The driver raises the supply before a faster clock and lowers it after a slower one. It takes the voltage from the factory trim of the chip. The RTOS tick keeps its period.

| Result | Meaning |
| --- | --- |
| `SF_OK` | HCLK runs at `hz` |
| `SF_ERR_NOT_SUPPORTED` | The chip does not list this rate, or an open timer cannot make its tick from the new PCLK1. SF32LB52 chips of the letter series, from revision A4, support no change |
| `SF_ERR_BUSY` | A driver is in the middle of a transfer, or its hardware cannot follow a change |
| `SF_ERR_INVALID_STATE` | Not a task, or the NOR has no clock of its own because an older BL2 started the image |
| `SF_ERR_IO` | The factory trim is missing or cannot be read |
| `SF_ERR_TIMEOUT` | DLL1 did not lock. The CPU runs from the crystal at 48 MHz |

Every error except `SF_ERR_TIMEOUT` leaves the clocks as they were. After `SF_ERR_BUSY`, wait for the transfer and try again.

On hardware a change takes 0.15 to 0.8 ms, mostly for the DLL and the supply. Interrupts are masked only around the switch itself. The tick shifts by about 1 µs per change.

### What the drivers do

| Driver | During a change |
| --- | --- |
| UART, SPI, I²C, I2S, PDM, GPTIM2, BTIM2, RTC, LPTIM on LPCLK | Unaffected. Transfers continue |
| DMA | Continues at the new rate |
| GPTIM1, BTIM1, ATIM | Keep counting with an adapted prescaler. The rate must allow the exact `tick_hz`. Each change shifts the count by a few microseconds, and a PWM output can show one short pulse. A running ATIM with `repetition` refuses |
| LCDC over QSPI, SDMMC | Keep their clock limits. A transfer in progress refuses |
| LCDC over DPI | Refuses while the panel is open |
| GPADC, TSEN, eFuse | A conversion or read in progress refuses |
| LPTIM on PCLK2, PTM cores, PTC counters of GPTIM1, BTIM1 and ATIM1 | Refuse while open |
| Bluetooth controller | Refuses from its start on, so select HCLK first |

HCLK also decides how fast the CPU and DMA serve a peripheral. Check a slow rate with the traffic of your product.

## Follow a change in your own driver

A driver whose timing depends on HCLK or a PCLK attaches an `sf_clock_client_t` while it is open. Drivers on `SF_CLOCK_PERI` need none.

```c
static sf_err_t prepare(void *user, const sf_clock_rates_t *next)
{
    struct my_device *dev = user;
    return next->pclk1_hz % dev->tick_hz ? SF_ERR_NOT_SUPPORTED
                                         : sf_driver_port_lock(&dev->port, 0);
}

static void apply(void *user, const sf_clock_rates_t *now)
{
    set_divider(user, now->pclk1_hz);
}

static void finish(void *user)
{
    sf_driver_port_unlock(&((struct my_device *)user)->port);
}
```

1. `prepare` runs in the calling task before anything changes. Return an error to refuse. Hold off new transfers until `finish`.
2. `apply` runs with interrupts masked right after a switch. Write the dividers and return. A change of DLL1 first moves HCLK to 48 MHz, so `apply` can run twice. Use the closest divider for the first rate.
3. `finish` runs in the calling task after every `prepare` that returned `SF_OK`, also when another client refused.

Hold the port lock from `sf_clock_attach` until the dividers match the clock, so that no change comes in between. Use `sf_clock_refuse` as `prepare` for hardware that cannot follow at all. Count polling timeouts for `SF_CLOCK_HCLK_MAX_HZ`, because HCLK can rise during the loop.

[`btim.c`](../components/btim/btim.c) is a complete example. [`prescaler.h`](../components/clock/prescaler.h) computes 16-bit timer prescalers.

## Peripheral clock gates

[`gate.h`](../components/clock/gate.h) switches the clocks of the HCPU peripherals. The functions work in any context, and each `SF_GATE_*` name stands for one peripheral:

| Function | Effect |
| --- | --- |
| `sf_clock_enable(gate)` | The clock is on |
| `sf_clock_disable(gate)` | The clock is off |
| `sf_clock_reset(gate)` | All registers of the peripheral have their reset values. The clock must be on |

There is no user count. The SDK drivers follow one rule: open turns the clock on and resets the peripheral, and close turns the clock off. Open does not check what the peripheral did before, so stop other code that uses its registers directly. The exceptions are:

| Peripheral | Clock and reset |
| --- | --- |
| DMAC1, PINMUX1, EFUSEC, GPIO1 | Several drivers use them, so the clock stays on |
| USART1–3 | Open writes all settings without a reset, and close restores the registers, because USART1 also serves the debug link. USART1 has no gate |
| GPADC, TSEN | On only during a conversion. The registers keep the reference trim, so there is no reset at open |
| CRC1, TRNG | On only during a call |
| PTC1, PTM1 | On from the first open counter or core to the last |
| MPI1 | On from the start of the PSRAM |

Call the same three functions in your own driver, and let only one driver switch a gate.

## Share DLL2 and DLL3

DLL2 feeds several devices, so its users share one rate:

```c
sf_err_t err = sf_clock_acquire(SF_CLOCK_DLL2, 288000000);
```

The first user starts it. Another user of the same rate shares it, and a request for a different rate returns `SF_ERR_BUSY`. `sf_clock_release` stops it after the last user, unless the boot NOR runs from it. In an XIP image it always does: [BL2](flash-and-boot.md#bl2-bootloader-componentsbootloader) runs the NOR from DLL2 at 288 MHz, so that HCLK can change while code executes from the NOR. On SF32LB58x, DLL2 supports up to 336 MHz (168 MHz DDR PSRAM), and `SF_CLOCK_DLL3` uses the same reference-counted acquire/release interface up to 288 MHz.

## Support another chip

1. Add `<chip>.c` with the table `sf_clock_points` and the functions of [`chip.h`](../components/clock/chip.h). Each row lists a rate, its source, the bus dividers and the lowest supply that carries it.
2. Reuse [`hpsys.c`](../components/clock/hpsys.c) and [`gate.c`](../components/clock/gate.c) if the chip has the same clock registers. Otherwise implement [`hw.h`](../components/clock/hw.h), the interface to the hardware-independent part in [`clock.c`](../components/clock/clock.c).
3. Select the files in [`BUILD.bazel`](../components/clock/BUILD.bazel). A core without a selection keeps its handoff clock, and `sf_clock_set_hclk` returns `SF_ERR_NOT_SUPPORTED`. The LCPU and the Lab simulator work this way.

`bazel test //components/clock:clock_test` checks the order of all steps, refusals, a failed lock and the sharing of DLL2 on the host.

## Limits

- The supply stays in the S0 and S1 modes of the vendor SDK. Its lower D modes stop DLL2 and with it the boot NOR.
- The current at each rate is not measured.
- Conflicts between users of a shared clock show at run time and not in `sdk.py plan`.
- SF32LB52 is tested on SF32LB52-LCD and SF32LB57 on Mosaico, from NOR with FreeRTOS, with all rates, the RTOS tick, GPTIM1, BTIM1 and ATIM1. SF32LB52-LCD also passes with RTX5. Bare metal is tested at 240 MHz only. The Mosaico panel is tested with LVGL and changes between frames, and PSRAM on SF32LB57-LCD from SRAM. SD cards, DPI panels and Bluetooth are not tested during a change.
