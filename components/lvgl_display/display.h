#ifndef SF_LVGL_DISPLAY_H
#define SF_LVGL_DISPLAY_H

#include "components/display/display.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Transfer outputs only. Each strip must hold at least one full-width
 * group of aligned rows. Pass a second strip to overlap drawing and I/O. */
typedef struct {
    void *buffer;
    void *buffer2;
    size_t buffer_size; /* Bytes per buffer. */
} sf_lvgl_config_t;

/* Zero-initialize and keep at a stable address. Use a single LVGL owner. */
typedef struct {
    lv_display_t *display;
    sf_err_t error; /* First failure observed by the UI owner, until retry. */

    /* Private state. The completion callback only publishes result. */
    sf_display_t output;
    sf_err_t result;
    bool pending;
} sf_lvgl_display_t;

/* Call after lv_init. The view is copied. Retain its driver and all buffers
 * until close. Framebuffer outputs supply their own buffers and take NULL config. */
sf_err_t sf_lvgl_display_open(const sf_display_t *output, const sf_lvgl_config_t *config,
                              sf_lvgl_display_t *ui);
/* Drain the last flush after lv_refr_now or before accessing the driver.
 * LVGL automatically waits before reusing a buffer. */
sf_err_t sf_lvgl_display_wait(sf_lvgl_display_t *ui);
/* Drain any outstanding flush and request a full repaint after recovery. */
sf_err_t sf_lvgl_display_retry(sf_lvgl_display_t *ui);
/* Also drains outstanding work. The caller still owns the underlying device. */
void sf_lvgl_display_close(sf_lvgl_display_t *ui);

#ifdef __cplusplus
}
#endif
#endif
