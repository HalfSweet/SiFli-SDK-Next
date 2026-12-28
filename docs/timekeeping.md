# HCPU timers and calendar

## Basic timers

[`//components/btim`](../components/btim/btim.h) provides `&sf_btim1` and `&sf_btim2` on SF32LB52 and SF32LB57. Each has a 32-bit counter, a 16-bit prescaler and a separate interrupt. Use [GPTIM](peripherals.md#general-purpose-timers-and-pwm) when the application needs PWM output.

```c
#include "components/btim/btim.h"

sf_err_t start_counter(sf_btim_handle_t *timer)
{
    const sf_btim_config_t config = {
        .tick_hz = 1000000,
        .period_ticks = 1ULL << 32,
    };
    sf_err_t err = sf_btim_open(&sf_btim1, &config, timer);
    if (err == SF_OK) {
        err = sf_btim_start(*timer);
        if (err != SF_OK) {
            sf_btim_close(*timer);
        }
    }
    return err;
}
```

BTIM1 uses PCLK1. BTIM2 uses 24 MHz on SF32LB52 and 48 MHz on SF32LB57. Select a tick rate that divides the source exactly with a divisor in 1–65536. BTIM1 [follows a change of HCLK](clock.md#what-the-drivers-do). The period spans 2–4,294,967,296 ticks. A one-tick period would set the reload register to zero and block the counter. Read the current tick with `sf_btim_count`. With the full period in the example, unsigned subtraction of two counts gives elapsed microseconds across a wrap if fewer than 2³² ticks have elapsed.

Set `one_shot` for a single interval. Set `on_update` to receive update interrupts at priority 5. Keep callbacks nonblocking. Without a callback, `sf_btim_elapsed` consumes the sticky update flag. Multiple updates coalesce. A pending one-shot update prevents restart until consumed or discarded with `sf_btim_stop`. Each start reloads the whole period.

Serialize open and close. All public functions run in task context. Open resets the timer. Stop other callers before `sf_btim_close`, which stops counting and turns off the clock of the timer.

## RTC calendar

[`//components/rtc`](../components/rtc/rtc.h) attaches to the always-on calendar on either HCPU. Opening a handle and reading time leave the clock source, divider, alarms, backup words and pad registers unchanged. Use the same clock domain consistently across all cores. The HCPU handle serializes local calls only.

```c
#include "components/rtc/rtc.h"
#include <stddef.h>

sf_err_t read_calendar(sf_rtc_datetime_t *now)
{
    sf_rtc_handle_t rtc;
    sf_err_t err = sf_rtc_open(&sf_rtc, NULL, &rtc);
    if (err != SF_OK) {
        return err;
    }
    err = sf_rtc_read(rtc, now);
    sf_err_t closed = sf_rtc_close(rtc);
    return err == SF_OK ? closed : err;
}
```

The calendar uses whole seconds in 24-hour format and dates from 2000 to 2099. The application chooses its time zone. A cold calendar returns `SF_ERR_INVALID_STATE`. An inherited 12-hour format or bypassed shadow mode returns `SF_ERR_NOT_SUPPORTED` on read. The driver reads time followed by date from the HCPU mirror, retries a colliding pair and checks the extra mirror synchronization flag on SF32LB57. A malformed BCD value or invalid date returns `SF_ERR_IO`. Reads only change the caller's result on success.

Call `sf_rtc_set` explicitly to initialize or correct the clock. The driver validates the date, derives the weekday and writes time and date in one initialization window. Cancel active alarms first. A wakeup timer, timestamp source, pending shift or another initialization blocks setting the calendar. Keep the board's low-frequency clock running. Setting the date selects 24-hour format and preserves the oscillator selection. With a null configuration or zero `clock_hz`, it keeps the existing divider. To set a divider as part of the same operation, supply the actual clock rate in Hz at open.

```c
const sf_rtc_config_t source = {.clock_hz = 32768};
const sf_rtc_datetime_t instant = {
    .year = 2028, .month = 2, .day = 29, .hour = 17, .minute = 15, .second = 0,
};
sf_rtc_handle_t rtc;
sf_err_t err = sf_rtc_open(&sf_rtc, &source, &rtc);
if (err == SF_OK) {
    err = sf_rtc_set(rtc, &instant);
    sf_rtc_close(rtc);
}
```

The prescaler uses DIVB = 256 and a fractional DIVA for integer input rates from 256 through 65,535 Hz. Synchronization waits are bounded. A timeout can occur after the write takes effect, so read the clock again before repeating the operation.

### Daily alarm

`sf_rtc_set_alarm(rtc, &alarm)` takes an [`sf_rtc_alarm_t`](../components/rtc/rtc.h) with `hour`, `minute`, `second`, `on_alarm` and optional `user`. It compares the time every day. The IRQ callback receives the handle and user pointer at priority 5. Keep it nonblocking. The application retains the callback context until successful cancellation or close.

An active or pending alarm, a competing interrupt source or an enabled RTC vector blocks arming. Cancel with `sf_rtc_cancel_alarm` before replacing the alarm. Closing releases only this handle's alarm and leaves the calendar running. If cancellation or close times out, retain the handle and retry. The driver configures the RTC interrupt for an awake HCPU. [Light sleep](power.md) routes the alarm as a wake source on request.

## Low-power timers

[`//components/lptim`](../components/lptim/lptim.h) exposes `&sf_lptim1` and `&sf_lptim2` on both HCPUs. Select `SF_LPTIM_LPCLK` for the board's low-frequency source or `SF_LPTIM_PCLK2` for the peripheral clock. Set `divider` to a power of two from 1 to 128 and `reload` to the hardware auto-reload threshold from 1 to 0xffffff. The application supplies a running source. HCLK cannot change while a timer on PCLK2 is open. Clock selection stays with the board. [Light sleep](power.md) borrows LPTIM1 for its timeout.

Open with `sf_lptim_open(&sf_lptim1, &config, &timer)`. A running unit or enabled interrupt or wakeup request blocks open. Each `sf_lptim_start` requests a counter reset and waits for hardware acknowledgement. With `one_shot` set, the counter stops after one overflow. Consume that event before restarting or discard it with `sf_lptim_stop`. If reset times out, restore the source and retry start or close with the same handle.

- `sf_lptim_count` returns the 24-bit count. On LPCLK it takes two consecutive equal samples. Failure to obtain a stable pair returns `SF_ERR_TIMEOUT` without changing the result.
- `sf_lptim_elapsed` consumes the overflow flag in polling mode. Multiple overflows can coalesce.
- `on_overflow(timer, user)` selects interrupt delivery at priority 5. Keep callbacks nonblocking. Polling for the same event returns `SF_ERR_INVALID_STATE`.
- `sf_lptim_close` stops the counter and releases the instance. Call from task context after quiescing other users.

## Nano example and tests

Build [`nano_timekeeping`](../examples/nano_timekeeping/main.c) with `sdk.py build nano_timekeeping`. It reads the calendar without changing it. In a debugger, inspect `calendar_status` and, on success, `calendar_sample`. A cold RTC leaves the measurement available. The application measures LPCLK ticks over a nominal 100 ms sleep using BTIM2 as a microsecond reference. Inspect `low_power_ticks` and `elapsed_us` after successful exit to estimate the low-frequency clock rate.

Run `bazel test //components/rtc:calendar_test //tests/timekeeping:timekeeping_test` for exhaustive date validation and both HCPU register models. The tests cover timer rollover, IRQ delivery, clock-domain synchronization, alarm cleanup, a midnight collision and the uninitialized-calendar path in the Nano example. Actual source frequency and sleep behavior require a hardware measurement.
