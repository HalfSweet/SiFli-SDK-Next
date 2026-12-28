#ifndef SF_LCDC_H
#define SF_LCDC_H

#include "components/driver/error.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_lcdc_controller sf_lcdc_controller_t;
extern const sf_lcdc_controller_t sf_lcdc1;

typedef struct sf_lcdc *sf_lcdc_handle_t;
typedef struct {
    uint32_t clock_hz; /* Maximum QSPI write clock. */
    uint32_t read_hz;  /* Maximum clock for both phases of a read. */
} sf_lcdc_config_t;

/* Exclusive LCDC1 ownership, SDR quad data, active-low CS, mode 0, no TE.
 * SYSCLK must remain stable. The application owns the pads and panel reset.
 * Call in task context, stop all users before close. */
sf_err_t sf_lcdc_open(const sf_lcdc_controller_t *controller, const sf_lcdc_config_t *config,
                      sf_lcdc_handle_t *out);
sf_err_t sf_lcdc_close(sf_lcdc_handle_t lcd);

/* Four-byte command, MSB first. Data is in wire order, 0-4 bytes on write
 * and 1-4 bytes on read. Reads sample DIO0. One CS assertion per call. */
sf_err_t sf_lcdc_write(sf_lcdc_handle_t lcd, uint32_t command, const uint8_t *data, size_t length);
sf_err_t sf_lcdc_read(sf_lcdc_handle_t lcd, uint32_t command, uint8_t *data, size_t length);

/* Stream a packed, word-aligned native RGB565 area with an even width.
 * The complete range must be readable by SF_MEM_MASTER_LCDC, which includes
 * constants in granted XIP flash. Keep pixels unchanged until this synchronous
 * call returns. Under an RTOS the calling task sleeps while pixels stream. */
sf_err_t sf_lcdc_write_rgb565(sf_lcdc_handle_t lcd, uint32_t command, const uint16_t *pixels,
                              uint16_t width, uint16_t height);

/* Same source constraints as above. A successful submission borrows pixels
 * until done(user, result), exactly once in the LCDC IRQ or during wait.
 * Rejected writes never call done. Do not block or reenter the driver there.
 * Other transfers and close report SF_ERR_BUSY while a write is pending. */
typedef void (*sf_lcdc_done_t)(void *user, sf_err_t result);
sf_err_t sf_lcdc_write_rgb565_async(sf_lcdc_handle_t lcd, uint32_t command, const uint16_t *pixels,
                                    uint16_t width, uint16_t height, sf_lcdc_done_t done,
                                    void *user);

/* The submitting task must wait if completion hasn't arrived. It sleeps when
 * the runtime can block it. This drains masked IRQs and aborts stalled hardware
 * before returning the source.
 * Returns SF_OK when no asynchronous write is pending and SF_ERR_BUSY while
 * another task waits for it. The callback carries the final result. */
sf_err_t sf_lcdc_wait(sf_lcdc_handle_t lcd);

#ifdef __cplusplus
}
#endif
#endif
