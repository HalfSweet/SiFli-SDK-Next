# Pinmux

[Pinmux](../components/pinmux/pinmux.h) routes a peripheral signal to a pad and changes the pad's
electrical settings. It runs before the scheduler starts and uses no heap or device registry.
Application and BSP code decide which pads to use and when to change them. Controller drivers
operate independently of Pinmux.

## Start with a part or board

The [pinmux52 example](../examples/pinmux52/) runs in SRAM on SF32LB52JUD6. It connects I²C1
SCL to PA41 and reads the SDA pad at runtime. It leaves the I²C controller stopped.

```sh
sdk.py init --example pinmux52 my-routing
sdk.py build my-routing
```

For your own product, select a physical board or an exact part in `product.yaml`. Add
`"@sifli_sdk//components/pinmux"` to the `deps` of the Bazel target compiling the C code.
The image transition selects the family and package. A BSP that hides the routing in its
implementation can use `implementation_deps`. No pad list or Pinmux configuration file is needed.

```c
#include "components/pinmux/pinmux.h"

sf_err_t route_clock(void)
{
    return sf_pin_connect(SF_PA41, SF_I2C1_SCL);
}

sf_err_t route_data(sf_pad_t pad)
{
    return sf_pin_connect(pad, SF_I2C1_SDA);
}
```

Both calls preserve pulls, input, drive strength, slew and Schmitt settings. To configure
the route and electrical settings together, use a designated initializer.

```c
sf_err_t route_scl(void)
{
    static const sf_pin_config_t clock = {
        .signal = SF_I2C1_SCL,
        .pull = SF_PULL_UP,
        .input = SF_INPUT_ENABLE,
    };
    return sf_pin_configure(SF_PA41, &clock);
}
```

Use the pull configuration appropriate for the wiring and bus speed. The example enables the
internal pull-up. Check the external pull-ups on the actual bus. Configure both signals before
starting the I²C controller. The [Nano helper](../components/boards/nano/i2c.c) uses PA41 and
PA42, which also serve as the Nano GPIO outputs. The [SF32LB57-LCD helper](../components/boards/sf32lb57-lcd/i2c.c)
uses PA22 and PA23. Additional devices on a bus use its existing handle and their own addresses.

## Values and operations

`sf_pad_t` denotes a physical pad such as `SF_PA41`, independent of its package pin number.
`sf_pin_available(pad)` checks PA and PB bonding on the selected part. The family also exposes its
internal memory pads (SA, SB or SC). Their presence does not imply that they are free for use.
Check the schematic, SiP wiring, ROM handoff and active memory interfaces before changing a pad.

`sf_signal_t` values such as `SF_SPI1_CLK` and `SF_GPIO` are four-byte C objects. Pass them by
value, including in application-owned tables. Use only the generated constants or copies of them.
Their encoding depends on the family and SDK revision. Translate persistent user settings to
these values in application code.

Every omitted field of a zero-initialized `sf_pin_config_t` retains its current setting.

| Field | Explicit values | Single-setting operation |
| --- | --- | --- |
| `signal` | A generated signal or `SF_SIGNAL_KEEP` | `sf_pin_connect` requires a signal |
| `pull` | `SF_PULL_NONE`, `SF_PULL_UP`, `SF_PULL_DOWN` | `sf_pin_set_pull` |
| `input` | `SF_INPUT_ENABLE`, `SF_INPUT_DISABLE` | `sf_pin_set_input` |
| `drive` | `SF_DRIVE_0` through `SF_DRIVE_3` | `sf_pin_set_drive` |
| `slew` | `SF_SLEW_FAST`, `SF_SLEW_SLOW` | `sf_pin_set_slew` |
| `schmitt` | `SF_SCHMITT_ENABLE`, `SF_SCHMITT_DISABLE` | `sf_pin_set_schmitt` |

Drive values are hardware codes. A pad with a single drive bit accepts levels 0 and 1 and has
no independent slew control. On SF52 this restriction applies to PA39 through PA42. Pull changes
on SF52 update the corresponding RTC bits on PA24–PA27 and PA34–PA44.

The C operations return `sf_err_t`. An invalid runtime pair, null configuration or out-of-range
setting returns `SF_ERR_INVALID_ARG` before hardware access. An unsupported electrical setting
returns `SF_ERR_NOT_SUPPORTED`. On SF56 the active low-frequency crystal reserves PA55 and PA56,
and changing either pad returns `SF_ERR_BUSY`.

## Routing rules

| Family | How the component selects the route |
| --- | --- |
| [SF52](../components/pinmux/generated/sf52.h) | Fixed and grouped signals use pad FSEL. I²C, UART and timer signals use FSEL plus a masked HPSYS_CFG PINR update. |
| [SF56](../components/pinmux/generated/sf56.h) | PINR fields use their individual widths and shifts. HPSYS controls PA routes and LPSYS controls PB routes. PINR takes priority over duplicated direct entries. |
| [SF57](../components/pinmux/generated/sf57.h) | An eight-bit FSEL selects a direct route first, then the PA matrix. For example, `SF_SPI1_CLK` selects 1 on PA28 and 24 on PA22. `SF_SPI1_CLK_MATRIX` explicitly selects 24 on either pad. |
| [SF58](../components/pinmux/generated/sf58.h) | Direct selectors depend on the pad and signal, including functions available in several groups. |

On SF57 the primary MPI1 DIO1 route on SA02 uses selector 1. The alternate is
`SF_MPI1_DIO1_FSEL4`. LCDC modes can share an FSEL. Configure the matching interface mode in
the display controller separately. Routing a signal leaves the peripheral protocol and clocks
under the controller's control.

The SDK supplies HCPU product platforms for SF52 and SF57. SF56 and SF58 have Pinmux backends,
SoC constraints and generated package data. A downstream HCPU platform for either family can
select the corresponding SoC constraint and pass the lowercase part via `//bazel:part`.
Complete SDK startup, memory and product profiles for these two families are outside Pinmux.

## Changing a live route

Stop transfers, drain pending interrupts and establish a safe initial output level before
connecting an output. The [Nano output helper](../components/boards/nano/output.c) prepares GPIO1
low before selecting `SF_GPIO`. The [SF32LB57-LCD SPI helper](../components/boards/sf32lb57-lcd/spi.c) drives
chip select inactive and connects SCLK last.

`sf_pin_save(pad, &state)` captures the pad register and its associated wake pull bits.
`sf_pin_restore(pad, &state)` accepts the same pad. The snapshot excludes controller-wide PINR
fields, GPIO latch and direction, peripheral state and clock gates. After moving a PINR signal,
explicitly reconnect it to restore the previous controller mapping. Restore or disconnect the
old pad as appropriate. The component keeps no ownership table and never disconnects another
pad on the caller's behalf.

Each hardware update masks local interrupts and restores the previous interrupt mask.
Serialize multi-pad operations and cross-core access in the caller. Changes to several pads
are separate operations. Save their state first if a failure requires rollback.

## Compile-time resolution and maintenance

The inline resolver checks the package and decodes the signal using ordinary C. With the SDK's
optimized GCC and Clang builds, visible constants can fold to a pad and a fixed route code.
A provably invalid pair produces a compiler diagnostic. Prefer `static const` for reusable fixed
configurations. When the compiler cannot prove the result, including in unoptimized builds, the
same API checks the arguments at runtime. Check return values in both cases.

The [generator](../components/pinmux/generate.py) reads the pinned [SiliconSchema model](../components/silicon_schema/model.py)
and local errata. Generated headers and [part mappings](../components/pinmux/parts.bzl) are
checked in. Firmware builds consume them directly. After updating the data, regenerate them
from the repository root with the SDK environment active and `clang-format` on PATH.

```sh
python3 -m components.pinmux.generate
python3 -m components.pinmux.generate --check
python3 -m unittest tests.test_pinmux
bazel test //tests:pinmux52_test //tests:pinmux57_test --test_output=errors
```
