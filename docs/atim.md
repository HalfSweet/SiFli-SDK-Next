# Advanced timers

Link [`//components/atim`](../components/atim/atim.h) to use ATIM1 on SF32LB52 or
ATIM1 and ATIM2 on SF32LB57. The controllers are `&sf_atim1` and, where available,
`&sf_atim2`. Each owns a 32-bit up-counter, a 16-bit prescaler, a repetition counter,
four primary PWM outputs and an optional update callback. Applications and BSPs
configure pad routing separately.

## Timing

Choose `tick_hz` as an exact divisor of PCLK1. The divisor must fit in 1–65536.
The timer [follows a change of HCLK](clock.md#what-the-drivers-do). A period lasts `period_ticks` counter
ticks, in the range 2–4294967295. A full update occurs after `repetition + 1` periods.
With `one_shot = true` the counter stops at the first full update. Repetition also
controls how often buffered compare values take effect during periodic PWM.

The following code starts 1 kHz periodic PWM with 25% duty on channel 1 and 75%
on channel 4. The caller owns the timer handle on success.

```c
#include "components/atim/atim.h"

sf_err_t start_outputs(sf_atim_handle_t *out)
{
    const sf_atim_config_t config = {.tick_hz = 1000000, .period_ticks = 1000};
    sf_atim_handle_t timer;
    sf_err_t err = sf_atim_open(&sf_atim1, &config, &timer);
    if (err != SF_OK) {
        return err;
    }
    err = sf_atim_pwm_set(timer, 1, 250);
    if (err == SF_OK) {
        err = sf_atim_pwm_set(timer, 4, 750);
    }
    if (err == SF_OK) {
        err = sf_atim_start(timer);
    }
    if (err != SF_OK) {
        sf_atim_close(timer);
        return err;
    }
    *out = timer;
    return SF_OK;
}
```

Configure active-high channels 1–4 while stopped. The high time ranges from zero
to the full period, inclusive. Use `sf_atim_pwm_set` on an active channel to queue
a duty change for the next update. `sf_atim_pwm_disable` disconnects one channel
immediately. PWM requires periodic mode.

## Ownership and events

- Each open claims an idle controller and leaves it stopped. Active slave timing,
  output configurations, interrupts, DMA, write protection, a configured break
  or dead-time register and latched breaks prevent acquisition.
- `sf_atim_start` reloads the period and repetition counter. Read current ticks
  within a period with `sf_atim_count(timer, &ticks)`. The optional
  `on_update(timer, user)` runs at IRQ priority 5 and must remain nonblocking.
- Starting a running timer or one with a pending one-shot callback returns
  `SF_ERR_BUSY`. Deliver the event or call `sf_atim_stop` to discard it.
  Stop disconnects all channels and retains configured duties for the next start.
- The driver enables only primary outputs. It leaves complementary outputs and
  automatic output recovery disabled. A latched break prevents a restart and
  returns `SF_ERR_IO`. The fault stays latched until `sf_atim_close`, and the
  next open resets the timer. Applications own the electrical idle state and
  recovery policy.
- Use task context for all API calls. Stop all other users before
  `sf_atim_close`, which disconnects outputs, stops the counter and turns off
  its clock.

Run `bazel test //tests/atim:atim_test` to check both families. The register model
covers 32-bit counts and compare values, all four primary outputs, repetition,
pending one-shot interrupts, break latching and concurrent ATIM1 and ATIM2 operation.
