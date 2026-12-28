#ifndef SF_CO5300_H
#define SF_CO5300_H

#include "components/display/display.h"
#include "components/lcdc/lcdc.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Size and setup sequence of one panel module. */
typedef struct sf_co5300_module sf_co5300_module_t;
extern const sf_co5300_module_t sf_co5300_sflcm1p85; /* SFLCM1p85 on the SF32LB57-LCD ribbon. */
/* H0214F002AMT003A, mounted upside down. It does not answer reads, so open cannot
 * detect a missing panel. */
extern const sf_co5300_module_t sf_co5300_h0214f002;
enum { SF_SFLCM1P85_WIDTH = 390, SF_SFLCM1P85_HEIGHT = 450 };
enum { SF_H0214F002_WIDTH = 480, SF_H0214F002_HEIGHT = 480 };

typedef struct sf_co5300 *sf_co5300_handle_t;

/* Reset and release the panel before opening. One panel can be open at a time.
 * The panel borrows its QSPI controller exclusively until close.
 * Brightness starts at zero. Draw the first frame before raising it. */
sf_err_t sf_co5300_open(sf_lcdc_handle_t lcd, const sf_co5300_module_t *module,
                        sf_co5300_handle_t *out);
sf_err_t sf_co5300_set_brightness(sf_co5300_handle_t panel, unsigned percent);
/* Word-aligned packed RGB565. x, y, width and height must all be even.
 * Task context only. The source is reusable on return. */
sf_err_t sf_co5300_write(sf_co5300_handle_t panel, uint16_t x, uint16_t y, uint16_t width,
                         uint16_t height, const uint16_t *pixels);
/* Borrow an asynchronous transfer output with the same layout as write.
 * Keep pixels valid until completion and call wait to drain a missing IRQ.
 * An invalid or closing panel returns a zero view. */
sf_display_t sf_co5300_display(sf_co5300_handle_t panel);
/* Stop all users first. A pending transfer rejects close with SF_ERR_BUSY.
 * Retry close if sleep entry fails. */
sf_err_t sf_co5300_close(sf_co5300_handle_t panel);

#ifdef __cplusplus
}
#endif
#endif
