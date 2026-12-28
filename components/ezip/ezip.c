#include "components/ezip/ezip.h"
#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "components/driver/port.h"
#include "components/memory/regions.h"
#include "components/power/lock.h"
#include "components/runtime/semaphore.h"
#include "components/runtime/time.h"
#include "ll_ezip.h"
#include <stdbool.h>

struct sf_ezip {
    sf_driver_port_t port;
    sf_sem_t finished;
    sf_dma_callback_t volatile done;
    void *user;
    uint32_t wait_ms; /* A generous limit for the time to decode. */
};

static struct sf_ezip unit;
/* The decoder closes an animation on its own after the last frame, without LL_EZIP_FLAG_END. */
enum { TERMINAL = LL_EZIP_FLAG_END | LL_EZIP_FLAG_CLOSED | LL_EZIP_FLAG_ERRORS };
enum { POLLS = 100000 }; /* Far above the time to read the header of a frame. */
#define STILL UINT32_MAX /* In place of the number of a frame. */

sf_err_t sf_ezip_open(sf_ezip_handle_t *out)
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
    if (!sf_sem_init(&unit.finished, 0, 1)) {
        sf_driver_port_release(&unit.port);
        return SF_ERR_NO_MEM;
    }
    sf_clock_enable(SF_GATE_EZIP1);
    sf_clock_reset(SF_GATE_EZIP1);
    NVIC_ClearPendingIRQ(EZIP_IRQn);
    NVIC_SetPriority(EZIP_IRQn, 5);
    *out = &unit;
    return SF_OK;
}

static sf_err_t lock(sf_ezip_handle_t ezip)
{
    if (ezip != &unit) {
        return SF_ERR_INVALID_ARG;
    }
    return __get_IPSR() ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&ezip->port, 0);
}

static bool wait_for(uint32_t flags)
{
    for (unsigned n = POLLS; !(ll_ezip_get_flags(hwp_ezip1) & flags); --n) {
        if (!n) {
            return false;
        }
    }
    return true;
}

static bool busy(void)
{
    return ll_ezip_is_busy(hwp_ezip1) || ll_ezip_is_animation_open(hwp_ezip1);
}

/* Damage can keep the decoder busy forever. Without a safe reset it stays so, and all later calls
 * see it in the registers. */
static void stop(void)
{
    uint32_t flags = ll_ezip_get_flags(hwp_ezip1);
    bool intact = (flags & LL_EZIP_FLAG_END) && !(flags & LL_EZIP_FLAG_ERRORS);
    NVIC_DisableIRQ(EZIP_IRQn);
    ll_ezip_set_it(hwp_ezip1, 0);
    ll_ezip_clear_flags(hwp_ezip1);
    if (intact && ll_ezip_is_animation_open(hwp_ezip1)) {
        /* The decoder still reads the header of the next frame. */
        ll_ezip_close_animation(hwp_ezip1);
        intact = wait_for(LL_EZIP_FLAG_CLOSED);
        ll_ezip_clear_flags(hwp_ezip1);
    }
    /* After an error, the next image fails even if the decoder is idle. */
    if (!intact && (LL_EZIP_RESET_WHILE_BUSY || !busy())) {
        sf_clock_reset(SF_GATE_EZIP1);
    }
    __DSB();
    NVIC_ClearPendingIRQ(EZIP_IRQn);
    if (unit.done) {
        unit.done = NULL;
        sf_power_release();
    }
}

void EZIP_IRQHandler(void)
{
    sf_dma_callback_t done = unit.done;
    uint32_t flags = done ? ll_ezip_get_flags(hwp_ezip1) : 0;
    if (flags & TERMINAL) {
        void *user = unit.user;
        bool fault = (flags & LL_EZIP_FLAG_ERRORS) != 0;
        stop();
        done(fault ? SF_DMA_ERROR : SF_DMA_DONE, user);
    }
}

sf_err_t sf_ezip_cancel(sf_ezip_handle_t ezip)
{
    sf_err_t err = lock(ezip);
    if (err == SF_OK) {
        NVIC_DisableIRQ(EZIP_IRQn);
        if (ezip->done) {
            /* The decoder cannot stop within an image, so wait for the end. */
            for (uint32_t ms = 0; ll_ezip_is_busy(hwp_ezip1) && ms < ezip->wait_ms; ++ms) {
                sf_sleep_ms(1);
            }
            stop();
        }
        err = busy() ? SF_ERR_TIMEOUT : SF_OK;
        sf_driver_port_unlock(&ezip->port);
    }
    return err;
}

sf_err_t sf_ezip_close(sf_ezip_handle_t ezip)
{
    sf_err_t err = lock(ezip);
    if (err == SF_OK) {
        bool busy = ezip->done || ll_ezip_is_busy(hwp_ezip1);
        if (!busy) {
            sf_clock_disable(SF_GATE_EZIP1);
            sf_sem_deinit(&ezip->finished);
        }
        sf_driver_port_unlock(&ezip->port);
        if (busy) {
            return SF_ERR_BUSY;
        }
        sf_driver_port_release(&ezip->port);
    }
    return err;
}

/* Needs the lock. `area` is for a still image. */
static sf_err_t start(const void *stream, const sf_ezip_area_t *area, uint32_t frame, void *pixels,
                      size_t size, sf_dma_callback_t done, void *user)
{
    if (unit.done || busy()) {
        return SF_ERR_BUSY;
    }
    sf_ezip_info_t info;
    sf_err_t err = sf_ezip_get_info(stream, &info);
    if (err != SF_OK) {
        return err;
    }
    if ((frame == STILL) != !info.frames) {
        return SF_ERR_INVALID_ARG;
    }
    if (info.window > LL_EZIP_WINDOW_SIZE) {
        return SF_ERR_NOT_SUPPORTED;
    }
    sf_ezip_area_t whole = {.width = info.width, .height = info.height};
    if (frame != STILL) {
        /* The decoder also reads the header of the frame after this one. */
        sf_ezip_frame_t header;
        err = sf_ezip_get_frame(stream, frame + 1 < info.frames ? frame + 1 : 0, &header);
        if (err == SF_OK) {
            err = sf_ezip_get_frame(stream, frame, &header);
        }
        if (err != SF_OK) {
            return err;
        }
        whole.width = info.width = header.area.width;
        whole.height = info.height = header.area.height;
    }
    if (!area) {
        area = &whole;
    }
    size_t needed = sf_ezip_output_size(&info, area);
    uintptr_t source = sf_mem_master_address(SF_MEM_MASTER_EZIP, stream, info.stream_size, false);
    uintptr_t destination = sf_mem_master_address(SF_MEM_MASTER_EZIP, pixels, needed, true);
    if (!source || !destination || (destination & 3u) || size < needed ||
        area->x + area->width > info.width || area->y + area->height > info.height) {
        return SF_ERR_INVALID_ARG;
    }
    unit.wait_ms = 100u + (uint32_t)info.width * info.height / 1000u;
    if (unit.wait_ms > SF_DRIVER_MAX_WAIT_MS) {
        unit.wait_ms = SF_DRIVER_MAX_WAIT_MS;
    }
    unit.user = user;
    unit.done = done;
    sf_power_acquire();
    ll_ezip_clear_flags(hwp_ezip1);
    ll_ezip_config(hwp_ezip1, &(ll_ezip_config_t){
                                  .source = source,
                                  .output = LL_EZIP_OUTPUT_MEMORY,
                                  .destination = destination,
                                  .x = area->x,
                                  .y = area->y,
                                  .width = area->width,
                                  .height = area->height,
                              });
    if (frame != STILL) {
        ll_ezip_open_animation(hwp_ezip1, frame);
        bool opened = wait_for(LL_EZIP_FLAG_END | LL_EZIP_FLAG_ERRORS) &&
                      !(ll_ezip_get_flags(hwp_ezip1) & LL_EZIP_FLAG_ERRORS);
        if (!opened) {
            stop();
            return SF_ERR_IO;
        }
        ll_ezip_clear_flags(hwp_ezip1);
    }
    ll_ezip_set_it(hwp_ezip1, TERMINAL);
    __DSB();
    NVIC_ClearPendingIRQ(EZIP_IRQn);
    ll_ezip_start(hwp_ezip1);
    NVIC_EnableIRQ(EZIP_IRQn);
    return SF_OK;
}

static sf_err_t begin(sf_ezip_handle_t ezip, const void *stream, const sf_ezip_area_t *area,
                      uint32_t frame, void *pixels, size_t size, sf_dma_callback_t done, void *user)
{
    if (!done) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(ezip);
    if (err == SF_OK) {
        err = start(stream, area, frame, pixels, size, done, user);
        sf_driver_port_unlock(&ezip->port);
    }
    return err;
}

sf_err_t sf_ezip_decode_async(sf_ezip_handle_t ezip, const void *stream, const sf_ezip_area_t *area,
                              void *pixels, size_t size, sf_dma_callback_t done, void *user)
{
    return begin(ezip, stream, area, STILL, pixels, size, done, user);
}

sf_err_t sf_ezip_decode_frame_async(sf_ezip_handle_t ezip, const void *stream, uint32_t frame,
                                    void *pixels, size_t size, sf_dma_callback_t done, void *user)
{
    return frame == STILL ? SF_ERR_INVALID_ARG
                          : begin(ezip, stream, NULL, frame, pixels, size, done, user);
}

static void finished(sf_dma_event_t event, void *user)
{
    *(volatile sf_dma_event_t *)user = event;
    (void)sf_sem_give(&unit.finished);
}

static sf_err_t decode(sf_ezip_handle_t ezip, const void *stream, const sf_ezip_area_t *area,
                       uint32_t frame, void *pixels, size_t size)
{
    sf_err_t err = lock(ezip);
    if (err != SF_OK) {
        return err;
    }
    volatile sf_dma_event_t event = SF_DMA_ERROR;
    err = start(stream, area, frame, pixels, size, finished, (void *)&event);
    if (err == SF_OK) {
        if (sf_sem_take(&ezip->finished, ezip->wait_ms)) {
            err = event == SF_DMA_DONE ? SF_OK : SF_ERR_IO;
        } else {
            NVIC_DisableIRQ(EZIP_IRQn);
            stop();
            (void)sf_sem_take(&ezip->finished, 0); /* The end can come after the timeout. */
            err = SF_ERR_TIMEOUT;
        }
    }
    sf_driver_port_unlock(&ezip->port);
    return err;
}

sf_err_t sf_ezip_decode(sf_ezip_handle_t ezip, const void *stream, const sf_ezip_area_t *area,
                        void *pixels, size_t size)
{
    return decode(ezip, stream, area, STILL, pixels, size);
}

sf_err_t sf_ezip_decode_frame(sf_ezip_handle_t ezip, const void *stream, uint32_t frame,
                              void *pixels, size_t size)
{
    return frame == STILL ? SF_ERR_INVALID_ARG : decode(ezip, stream, NULL, frame, pixels, size);
}
