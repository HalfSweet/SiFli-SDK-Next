#ifndef SF_LCDC_DPI_H
#define SF_LCDC_DPI_H

#include "components/lcdc/lcdc.h"
#include "components/display/display.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_lcdc_dpi *sf_lcdc_dpi_handle_t;
typedef struct {
    uint32_t clock_hz; /* Exact divisor of SYSCLK. HCLK cannot change while open. */
    uint16_t width, height;
    uint16_t hsync, hbp, hfp; /* Pixel clocks. */
    uint16_t vsync, vbp, vfp; /* Rows. */
    bool invert_pclk, invert_hsync, invert_vsync, invert_de;
    uint16_t *pixels;   /* Front, packed word-aligned RGB565, even width. */
    uint16_t *pixels2;  /* Optional second frame of the same size. */
    uint32_t *lines[2]; /* Separate 64-byte-aligned SRAM buffers, width words each. */
} sf_lcdc_dpi_config_t;

/* Starts continuous RGB888 DPI output. All buffers must be disjoint and
 * writable in memory granted to SF_MEM_MASTER_LCDC. Keep them live and
 * reserve the two scratch lines exclusively for LCDC until close. */
sf_err_t sf_lcdc_dpi_open(const sf_lcdc_controller_t *controller,
                          const sf_lcdc_dpi_config_t *config, sf_lcdc_dpi_handle_t *out);

/* Borrow an idle output. A single live frame permits tearing. With two
 * frames, draw only into the back. Presentation finishes after two fresh
 * line-1 markers. On failure LCDC restarts on the previous front. Drain
 * each presentation with wait, which also works with interrupts masked.
 * Returns an empty view if the output is invalid or busy. */
sf_display_t sf_lcdc_dpi_display(sf_lcdc_dpi_handle_t dpi);

/* Wait for a new scan of line 1. Report an underrun or overflow as SF_ERR_IO.
 * Both wait_frame and close return SF_ERR_BUSY during a presentation. */
sf_err_t sf_lcdc_dpi_wait_frame(sf_lcdc_dpi_handle_t dpi);
sf_err_t sf_lcdc_dpi_close(sf_lcdc_dpi_handle_t dpi);

#ifdef __cplusplus
}
#endif
#endif
