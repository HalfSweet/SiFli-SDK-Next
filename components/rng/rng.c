#include "components/rng/rng.h"
#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "components/power/lock.h"
#include "ll_rng.h"
#include <stdatomic.h>
#include <string.h>

static atomic_flag claimed = ATOMIC_FLAG_INIT;
enum {
    FLAGS = TRNG_IRQ_SEED_GEN_DONE | TRNG_IRQ_RAND_NUM_AVAIL | TRNG_IRQ_PRNG_LOCKUP,
    STOP = TRNG_CTRL_GEN_RAND_NUM_STOP | TRNG_CTRL_GEN_SEED_STOP,
};

static sf_err_t wait_ready(uint32_t event, uint32_t valid)
{
    for (unsigned n = 0; n < 100000; ++n) {
        uint32_t status = READ_REG(hwp_trng->IRQ);
        if (status & TRNG_IRQ_PRNG_LOCKUP) {
            return SF_ERR_IO;
        }
        if ((status & event) && READ_BIT(hwp_trng->STAT, valid)) {
            return SF_OK;
        }
    }
    return SF_ERR_TIMEOUT;
}

static sf_err_t generate(uint8_t *bytes, size_t size)
{
    /* Re-seed on each request. Discard stale W1C events before each trigger. */
    WRITE_REG(hwp_trng->CTRL, STOP);
    WRITE_REG(hwp_trng->IRQ, LL_RNG_IRQ_MASK_FIELD | FLAGS);
    ll_rng_set_use_ext_seed(hwp_trng, 0);
    ll_rng_start_seed(hwp_trng);
    sf_err_t err = wait_ready(TRNG_IRQ_SEED_GEN_DONE, TRNG_STAT_SEED_VALID);
    size_t used = 0;
    while (err == SF_OK && used < size) {
        ll_rng_clear_interrupt_flag(hwp_trng);
        ll_rng_start(hwp_trng);
        err = wait_ready(TRNG_IRQ_RAND_NUM_AVAIL, TRNG_STAT_RAND_NUM_VALID);
        if (err != SF_OK) {
            break;
        }
        ll_rng_suspend(hwp_trng);
        uint32_t words[8];
        ll_rng_read_all(hwp_trng, words);
        if (ll_rng_get_lockup_flag(hwp_trng)) {
            err = SF_ERR_IO;
            break;
        }
        ll_rng_stop(hwp_trng);
        size_t count = size - used < sizeof(words) ? size - used : sizeof(words);
        memcpy(bytes + used, words, count);
        used += count;
    }
    if (err != SF_OK && used) {
        memset(bytes, 0, used);
    }
    return err;
}

sf_err_t sf_rng_fill(void *buffer, size_t size)
{
    if (!size) {
        return SF_OK;
    }
    if (!buffer || size - 1 > UINTPTR_MAX - (uintptr_t)buffer) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    if (atomic_flag_test_and_set_explicit(&claimed, memory_order_acquire)) {
        return SF_ERR_BUSY;
    }
    sf_power_acquire();
    sf_clock_enable(SF_GATE_TRNG);
    sf_clock_reset(SF_GATE_TRNG);
    sf_err_t err = generate(buffer, size);
    sf_clock_disable(SF_GATE_TRNG);
    sf_power_release();
    atomic_flag_clear_explicit(&claimed, memory_order_release);
    return err;
}
