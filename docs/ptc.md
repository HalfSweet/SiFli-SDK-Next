# Timer event counting with PTC1

The SF32LB52 HCPU can count timer events in hardware without a CPU interrupt per event. Link [`//components/ptc`](../components/ptc/ptc.h) and select one of four counters. Channel `n` pairs PTC1 task `n` with its internal 32-bit word `MEMn`. Each accepted rising edge adds one. The public API accepts only a named event and a channel. It exposes no destination address, DMA buffer or pin configuration.

SF32LB57 uses a different HCPU peripheral, PTM1. The PTC1 component is available only on SF32LB52 HCPU. It leaves LCPU PTC2 untouched.

## Choosing an event

| Timer | Update event | Channel events |
| --- | --- | --- |
| GPTIM1 | `SF_PTC_GPTIM1_UPDATE` | `SF_PTC_GPTIM1_CH1` through `SF_PTC_GPTIM1_CH4` |
| GPTIM2 | `SF_PTC_GPTIM2_UPDATE` | `SF_PTC_GPTIM2_CH1` |
| BTIM1 | `SF_PTC_BTIM1_UPDATE` | — |
| BTIM2 | `SF_PTC_BTIM2_UPDATE` | — |
| ATIM1 | `SF_PTC_ATIM1_UPDATE` | `SF_PTC_ATIM1_CH1` through `SF_PTC_ATIM1_CH4` |

Configure the source timer separately. For example, after opening [BTIM1](timekeeping.md#basic-timers) and before starting it, arm the counter with the following function.

```c
#include "components/ptc/ptc.h"

sf_err_t count_updates(sf_ptc_handle_t *counter)
{
    const sf_ptc_config_t config = {
        .channel = 1,
        .event = SF_PTC_BTIM1_UPDATE,
    };
    return sf_ptc_open(&sf_ptc1, &config, counter);
}
```

Start the timer and call `sf_ptc_count(counter, &value)` with a `uint32_t` output. Reading leaves the counter running. Take a baseline after any timer setup that can generate software update events. Unsigned subtraction between two readings gives the number of accepted events across wrap when fewer than 2³² events occurred. A timer's sticky update flag can cover many such events.

## Ownership and cleanup

Serialize all opens and closes on PTC1, and call the API in task context. The first open resets PTC1, and each counter starts from zero. Keep other PTC programs and raw register access off this controller. HCLK cannot [change](clock.md#what-the-drivers-do) while a counter of GPTIM1, BTIM1 or ATIM1 events is open, because the timer would add an event.

Stop the timer source and let the last transfer finish before `sf_ptc_close(counter)`. PTC1 lacks a per-task busy indication. A read while an event is in flight can still show the preceding value. Close clears the channel's completion flag and releases the pair. The last close turns off the clock of PTC1. The driver installs no IRQ handler.

A transfer error on the chosen task returns `SF_ERR_IO` from count. Discard the measurement and close the handle. The hardware can only clear the errors of all tasks together, so the channel keeps the error until all counters are closed and the next open resets PTC1.

Run `bazel test //tests/ptc:ptc_test` to boot the [SF32LB52 firmware fixture](../tests/ptc/main.c) under Unicorn. The register model checks target addresses, all event selectors, simultaneous counters, the reset at open, rollover and fault handling. Peak sustainable event rate and event delivery under bus contention require measurement on silicon.
