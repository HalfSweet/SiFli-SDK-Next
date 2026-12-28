#ifndef SF_DISPLAY_H
#define SF_DISPLAY_H

#include "components/driver/error.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t x, y, width, height;
} sf_rect_t;

typedef enum {
    SF_PIXEL_RGB565,
    SF_PIXEL_RGB888,
    SF_PIXEL_ARGB8888,
} sf_pixel_format_t;

typedef enum {
    SF_DISPLAY_TRANSFER,
    SF_DISPLAY_FRAMEBUFFER,
} sf_display_mode_t;

/* Completion may run inline, in an interrupt or inside wait. Do not block,
 * submit more work or call a GUI library from it. */
typedef void (*sf_display_done_t)(void *user, sf_err_t result);

typedef struct {
    /* Origin and extent in pixels, 0 or 1 for unrestricted axes.
     * Pixels are tightly packed, native-endian and borrowed until done. */
    uint16_t align_x, align_y;
    sf_err_t (*submit)(void *context, const sf_rect_t *area, const void *pixels,
                       sf_display_done_t done, void *user);
} sf_display_transfer_t;

typedef struct {
    /* Byte stride. With pixels2 == NULL, draw directly into pixels.
     * Otherwise pixels is the initial front and pixels2 the back.
     * Present the back only after drawing the entire update. Success
     * releases the old front for drawing. Failure releases the back.
     * Get a fresh view before attaching another producer. */
    void *pixels;
    void *pixels2;
    size_t stride;
    sf_err_t (*present)(void *context, void *pixels, sf_display_done_t done, void *user);
} sf_display_framebuffer_t;

/* Borrowed view of an open output. Keep the driver and its storage alive.
 * Serialize access through one producer with at most one outstanding job.
 * On SF_OK, submit/present delivers exactly one completion. A rejected job
 * retains nothing and never completes. The rectangle is copied on submission.
 * wait drains an accepted job, including its callback, even on timeout or
 * failure. It returns SF_OK when idle. With no wait, completion is inline. */
typedef struct {
    uint16_t width, height;
    sf_pixel_format_t format;
    sf_display_mode_t mode;
    void *context;
    sf_err_t (*wait)(void *context);
    union {
        sf_display_transfer_t transfer;
        sf_display_framebuffer_t framebuffer;
    };
} sf_display_t;

#ifdef __cplusplus
}
#endif
#endif
