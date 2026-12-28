#include "components/power/lock.h"
#include <stdatomic.h>

static atomic_uint holds;

void sf_power_acquire(void)
{
    atomic_fetch_add_explicit(&holds, 1, memory_order_relaxed);
}

void sf_power_release(void)
{
    if (!atomic_fetch_sub_explicit(&holds, 1, memory_order_relaxed)) {
        __builtin_trap();
    }
}

unsigned sf_power_holds(void)
{
    return atomic_load_explicit(&holds, memory_order_relaxed);
}
