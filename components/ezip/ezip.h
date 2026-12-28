#ifndef SF_EZIP_H
#define SF_EZIP_H

#include "components/driver/error.h"
#include "components/driver/event.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Decoded pixels in memory order. The colors of a palette become ARGB8888. */
typedef enum {
    SF_EZIP_RGB565,   /* Native halfword. */
    SF_EZIP_ARGB8565, /* Native RGB565 halfword, alpha. */
    SF_EZIP_RGB888,   /* Blue, green, red. */
    SF_EZIP_ARGB8888, /* Blue, green, red, alpha. */
    SF_EZIP_L8,       /* Luminance or alpha, whichever the image holds. */
    SF_EZIP_AL88,     /* Luminance, alpha. */
} sf_ezip_format_t;

typedef struct {
    uint32_t stream_size; /* Bytes. */
    uint16_t width;
    uint16_t height;
    uint16_t window;     /* The farthest distance of a match in bytes. */
    uint16_t block_rows; /* The rows of one block, 0 for a solid stream. */
    sf_ezip_format_t format;
    uint8_t pixel_size; /* Bytes. */
    uint32_t frames;    /* 0 for a still image. */
    uint32_t plays;     /* Of an animation. 0 repeats it forever. */
} sf_ezip_info_t;

typedef struct {
    uint16_t x, y, width, height;
} sf_ezip_area_t;

/* Read the header of a word-aligned stream. Any context. SF_ERR_INVALID_ARG reports other data. */
sf_err_t sf_ezip_get_info(const void *stream, sf_ezip_info_t *out);

/* What happens to the area of a frame before the next one. */
typedef enum {
    SF_EZIP_KEEP,
    SF_EZIP_CLEAR,   /* To transparent black. */
    SF_EZIP_RESTORE, /* To the pixels before this frame. */
} sf_ezip_dispose_t;

/* Animations of ezip_images() overwrite the area and keep it. Other tools use all values. */
typedef struct {
    sf_ezip_area_t area; /* The part of the picture that the frame changes. */
    uint32_t delay_ms;   /* Until the next frame. */
    sf_ezip_dispose_t dispose;
    bool blend; /* Blend with the picture in place of overwriting it. */
} sf_ezip_frame_t;

/* Read the header of a frame, from 0. Any context. */
sf_err_t sf_ezip_get_frame(const void *stream, uint32_t frame, sf_ezip_frame_t *out);

/* Bytes that the decoder writes for an area: packed rows, rounded up to whole words. */
static inline size_t sf_ezip_output_size(const sf_ezip_info_t *info, const sf_ezip_area_t *area)
{
    size_t pixels = (size_t)area->width * area->height;
    return (pixels * info->pixel_size + 3u) & ~(size_t)3u;
}

typedef struct sf_ezip *sf_ezip_handle_t;

/* The HCPU has one decoder. Use task context and quiesce other callers before close. */
sf_err_t sf_ezip_open(sf_ezip_handle_t *out);
sf_err_t sf_ezip_close(sf_ezip_handle_t ezip);

/* Decode an area, or the whole image for a null area, into packed rows without a gap. Both
 * addresses are multiples of 4. `size` is at least sf_ezip_output_size(). SF_MEM_MASTER_EZIP
 * must be able to read the stream and to write the pixels. The calling task sleeps while the
 * decoder works. SF_ERR_NOT_SUPPORTED reports a window above the 2048 bytes of SF32LB57.
 *
 * Decode intact streams only and check data from outside the firmware before it gets here. A
 * damaged stream can give SF_ERR_IO, SF_ERR_TIMEOUT or wrong pixels, and the decoder can overwrite
 * memory behind the pixels, as it takes no limit for its output. After a timeout the decoder of
 * SF32LB52 can stay busy until the chip restarts. */
sf_err_t sf_ezip_decode(sf_ezip_handle_t ezip, const void *stream, const sf_ezip_area_t *area,
                        void *pixels, size_t size);

/* Retain the stream and the pixels until DONE or ERROR in IRQ context, or until cancel returns.
 * Do not call this driver from the callback. One image at a time. */
sf_err_t sf_ezip_decode_async(sf_ezip_handle_t ezip, const void *stream, const sf_ezip_area_t *area,
                              void *pixels, size_t size, sf_dma_callback_t done, void *user);
/* Decode the area of one frame of an animation, in any order of the frames. The pixels are packed
 * rows as for an area of an image. The caller keeps the time and draws the area into its picture.
 * SF_ERR_INVALID_ARG also reports a still image or a damaged table of frames. */
sf_err_t sf_ezip_decode_frame(sf_ezip_handle_t ezip, const void *stream, uint32_t frame,
                              void *pixels, size_t size);
sf_err_t sf_ezip_decode_frame_async(sf_ezip_handle_t ezip, const void *stream, uint32_t frame,
                                    void *pixels, size_t size, sf_dma_callback_t done, void *user);

/* Idempotent. The decoder cannot stop within an image, so this waits for the end and drops the
 * callback. */
sf_err_t sf_ezip_cancel(sf_ezip_handle_t ezip);

#ifdef __cplusplus
}
#endif
#endif
