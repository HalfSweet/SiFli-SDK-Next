# GPTIM input capture

Link [`//components/timer:capture`](../components/timer/capture.h) to timestamp
edges on GPTIM1 or GPTIM2 on SF32LB52 and SF32LB57 HCPU. Each channel 1–4
latches the timer count from its matching direct input. The application or
BSP routes the input separately. Channels on one timer share its clock,
period, start and stop.

## Measuring an interval

The following function starts a 1 MHz timer and arms channel 1 for rising
edges. The caller owns the returned handle and calls `sf_timer_close` after
sampling.

```c
#include "components/timer/capture.h"

sf_err_t start_capture(sf_timer_handle_t *out)
{
    const sf_timer_config_t base = {.tick_hz = 1000000, .period_ticks = 65536};
    const sf_capture_config_t input = {.edge = SF_CAPTURE_RISING};
    sf_timer_handle_t timer;
    sf_err_t err = sf_timer_open(&sf_gptim1, &base, &timer);
    if (err != SF_OK) {
        return err;
    }
    err = sf_capture_set(timer, 1, &input);
    if (err == SF_OK) {
        err = sf_timer_start(timer);
    }
    if (err != SF_OK) {
        sf_timer_close(timer);
        return err;
    }
    *out = timer;
    return SF_OK;
}
```

Poll `sf_capture_read(timer, 1, &sample)` from task context. On `SF_OK`,
`sample.ticks` holds the edge timestamp. Each channel has a single hardware
latch. If `sample.overcapture` is true, at least one capture was overwritten.
Discard the affected interval and collect a fresh pair of timestamps.
`SF_ERR_BUSY` means no capture is pending or the timer lock is in use.
All errors leave the sample untouched.

For the settings above, two successive timestamps less than 65,536 µs apart
give the interval in microseconds as `(uint16_t)(second.ticks - first.ticks)`.
For another period `p`, use `(second.ticks + p - first.ticks) % p` with
32-bit unsigned arithmetic. This also assumes an interval shorter than one
period. Choose a slower tick for longer intervals. The optional timer
`on_update` callback signals counter wraps independently at IRQ priority 5.
Its delivery time alone cannot tell which side of a wrap a pending edge fell
on. Keep blocking calls out of the callback.

## Channel configuration

| Field | Meaning |
| --- | --- |
| `edge` | `SF_CAPTURE_RISING`, `SF_CAPTURE_FALLING` or `SF_CAPTURE_BOTH`. The latch holds a timestamp only, so both-edge mode does not identify edge direction. |
| `divider` | Capture every 1, 2, 4 or 8 matching edges. Zero selects 1. |
| `filter` | Hardware ICxF filter code from 0 to 15. Zero bypasses filtering. |

Use a periodic timer and call `sf_capture_set` or `sf_capture_disable` while
stopped. One-shot timers reject capture with `SF_ERR_NOT_SUPPORTED`.
`sf_timer_stop` discards unread events and keeps the channel configurations
for the next start. Disable all capture channels before enabling PWM on the
same timer, and disable all PWM channels before configuring capture.
Conflicting mode changes return `SF_ERR_BUSY`. See the
[timer guide](peripherals.md) for input clocks and PWM.

Run `bazel test //tests/capture:capture_test` for offline firmware tests on
both families. These model capture registers, counter wraps, overwritten
samples, concurrent channel flags and PWM transitions. Pad routing, digital
filter timing and physical edge rates need hardware validation.

## Quadrature encoders

Link [`//components/timer:encoder`](../components/timer/encoder.h) for two-phase position sensing. Route the two inputs to CH1 and CH2 of the same GPTIM. The encoder takes the whole timer and counts both edges on both inputs. A complete A/B cycle advances or retreats by four counts. Open starts counting immediately. A stopped timer still owns its controller, so close any timer handle before opening the encoder.

```c
#include "components/timer/encoder.h"

sf_err_t open_knob(sf_encoder_handle_t *knob)
{
    const sf_encoder_config_t config = {.filter = 0, .reverse = false};
    return sf_encoder_open(&sf_gptim1, &config, knob);
}
```

`sf_encoder_read(knob, &position)` gives a `uint16_t` snapshot. Read once for a baseline and then often enough to keep the displacement below 32768 counts between samples. Compute the signed movement across wrap with the following function.

```c
int32_t movement(uint16_t previous, uint16_t current)
{
    uint16_t delta = (uint16_t)(current - previous);
    return delta < 32768 ? delta : (int32_t)delta - 65536;
}
```

`reverse` inverts phase A. The same hardware filter code from 0 through 15 applies to both inputs. Zero bypasses filtering. Select a filter that passes the maximum expected edge rate. The number of counts per detent and the need for switch debouncing depend on the encoder. Stop all readers before `sf_encoder_close(knob)`. The driver uses no interrupts and leaves pad restoration to the caller.
