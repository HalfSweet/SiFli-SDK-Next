#include "components/extdma/extdma.h"
#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "components/driver/port.h"
#include "components/memory/regions.h"
#include "components/power/lock.h"
#include "ll_extdma.h"
#include <stdbool.h>

struct sf_extdma {
    sf_driver_port_t port;
    uint32_t pattern;
    sf_dma_callback_t volatile done;
    void *user;
};

static struct sf_extdma unit;
enum { FAULTS = EXTDMA_ISR_TEIF | EXTDMA_ISR_OFIF, TERMINAL = FAULTS | EXTDMA_ISR_TCIF };

sf_err_t sf_extdma_open(sf_extdma_handle_t *out)
{
    if (!out) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err = sf_driver_port_claim(&unit.port, 1);
    if (err != SF_OK) {
        return err;
    }
    sf_clock_enable(SF_GATE_EXTDMA);
    sf_clock_reset(SF_GATE_EXTDMA);
    ll_extdma_cmpr_disable(hwp_extdma);
    ll_extdma_clear_flag_gif(hwp_extdma);
    NVIC_ClearPendingIRQ(EXTDMA_IRQn);
    NVIC_SetPriority(EXTDMA_IRQn, 5);
    *out = &unit;
    return SF_OK;
}

static sf_err_t lock(sf_extdma_handle_t engine)
{
    if (engine != &unit) {
        return SF_ERR_INVALID_ARG;
    }
    return __get_IPSR() ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&engine->port, 0);
}

static void stop(bool abort)
{
    NVIC_DisableIRQ(EXTDMA_IRQn);
    if (abort) {
        /* Stop fetches before releasing either buffer, including on timeout. */
        sf_clock_reset(SF_GATE_EXTDMA);
    }
    WRITE_REG(hwp_extdma->CCR, 0);
    ll_extdma_clear_flag_gif(hwp_extdma);
    NVIC_ClearPendingIRQ(EXTDMA_IRQn);
    __DSB();
    unit.user = NULL;
    if (unit.done) {
        unit.done = NULL;
        sf_power_release();
    }
}

void EXTDMA_IRQHandler(void)
{
    sf_dma_callback_t done = unit.done;
    if (!done) {
        return;
    }
    uint32_t status = ll_extdma_get_isr(hwp_extdma);
    if (status & TERMINAL) {
        void *user = unit.user;
        bool fault = (status & FAULTS) != 0;
        stop(fault);
        done(fault ? SF_DMA_ERROR : SF_DMA_DONE, user);
    }
}

sf_err_t sf_extdma_cancel(sf_extdma_handle_t engine)
{
    sf_err_t err = lock(engine);
    if (err == SF_OK) {
        NVIC_DisableIRQ(EXTDMA_IRQn);
        if (engine->done) {
            stop(true);
        }
        sf_driver_port_unlock(&engine->port);
    }
    return err;
}

sf_err_t sf_extdma_close(sf_extdma_handle_t engine)
{
    sf_err_t err = lock(engine);
    if (err == SF_OK) {
        bool busy = engine->done != NULL;
        if (!busy) {
            sf_clock_disable(SF_GATE_EXTDMA);
        }
        sf_driver_port_unlock(&engine->port);
        if (busy) {
            return SF_ERR_BUSY;
        }
        sf_driver_port_release(&engine->port);
    }
    return err;
}

static sf_err_t run(sf_extdma_handle_t engine, void *dst, const void *src, uint32_t pattern,
                    size_t size, sf_dma_callback_t done, void *user)
{
    bool fill = !src;
    if (fill) {
        src = &unit.pattern;
    }
    uintptr_t a = sf_mem_master_address(SF_MEM_MASTER_EXTDMA, src, fill ? 4 : size, false);
    uintptr_t b = sf_mem_master_address(SF_MEM_MASTER_EXTDMA, dst, size, true);
    if (!a || !b || ((a | b | size) & 3u) || size / 4 > EXTDMA_CNDTR_NDT ||
        (a <= b ? b - a < (fill ? 4u : size) : a - b < size)) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(engine);
    if (err != SF_OK) {
        return err;
    }
    if (engine->done) {
        sf_driver_port_unlock(&engine->port);
        return SF_ERR_BUSY;
    }
    engine->pattern = pattern;
    engine->user = user;
    engine->done = done;
    if (done) {
        sf_power_acquire();
    }
    uint32_t control = LL_EXTDMA_SRCSIZE_WORD | LL_EXTDMA_DSTSIZE_WORD | EXTDMA_CCR_DSTINC;
    if (!fill) {
        control |= EXTDMA_CCR_SRCINC;
    }
    if (done) {
        control |= EXTDMA_CCR_TCIE | EXTDMA_CCR_TEIE | EXTDMA_CCR_OFIE;
    }
    WRITE_REG(hwp_extdma->CCR, control);
    ll_extdma_clear_flag_gif(hwp_extdma);
    ll_extdma_set_src_addr(hwp_extdma, a);
    ll_extdma_set_dst_addr(hwp_extdma, b);
    ll_extdma_set_ndt_words(hwp_extdma, size / 4);
    __DSB();
    ll_extdma_enable(hwp_extdma);
    if (done) {
        NVIC_EnableIRQ(EXTDMA_IRQn);
    } else {
        err = SF_ERR_TIMEOUT;
        for (size_t n = size * 2 + 1024; n; --n) {
            uint32_t flags = ll_extdma_get_isr(hwp_extdma);
            if (flags & TERMINAL) {
                err = (flags & FAULTS) ? SF_ERR_IO : SF_OK;
                break;
            }
        }
        stop(err != SF_OK);
    }
    sf_driver_port_unlock(&engine->port);
    return err;
}

sf_err_t sf_extdma_copy(sf_extdma_handle_t engine, void *dst, const void *src, size_t size)
{
    return src ? run(engine, dst, src, 0, size, NULL, NULL) : SF_ERR_INVALID_ARG;
}

sf_err_t sf_extdma_fill(sf_extdma_handle_t engine, void *dst, uint32_t pattern, size_t size)
{
    return run(engine, dst, NULL, pattern, size, NULL, NULL);
}

sf_err_t sf_extdma_copy_async(sf_extdma_handle_t engine, void *dst, const void *src, size_t size,
                              sf_dma_callback_t done, void *user)
{
    return src && done ? run(engine, dst, src, 0, size, done, user) : SF_ERR_INVALID_ARG;
}

sf_err_t sf_extdma_fill_async(sf_extdma_handle_t engine, void *dst, uint32_t pattern, size_t size,
                              sf_dma_callback_t done, void *user)
{
    return done ? run(engine, dst, NULL, pattern, size, done, user) : SF_ERR_INVALID_ARG;
}
