#ifndef SF_HTM_H070A20_H
#define SF_HTM_H070A20_H

#include "components/lcdc/dpi.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SF_HTM_H070A20_WIDTH = 1024,
    SF_HTM_H070A20_HEIGHT = 600,
    SF_HTM_H070A20_BYTES = SF_HTM_H070A20_WIDTH * SF_HTM_H070A20_HEIGHT * sizeof(uint16_t)
};

/* A01 panel, RGB888 parallel bus with RGB565 source. Keep both frames
 * accessible to LCDC until sf_lcdc_dpi_close succeeds. bytes is the size
 * of each frame. Pass NULL for pixels2 to use one live frame.
 * Board code controls routing, reset and backlight. */
sf_err_t sf_htm_h070a20_open(const sf_lcdc_controller_t *controller, uint16_t *pixels,
                             uint16_t *pixels2, size_t bytes, sf_lcdc_dpi_handle_t *out);

#ifdef __cplusplus
}
#endif
#endif
