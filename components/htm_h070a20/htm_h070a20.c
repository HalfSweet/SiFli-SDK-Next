#include "components/htm_h070a20/htm_h070a20.h"

sf_err_t sf_htm_h070a20_open(const sf_lcdc_controller_t *controller, uint16_t *pixels,
                             uint16_t *pixels2, size_t bytes, sf_lcdc_dpi_handle_t *out)
{
    if (bytes < SF_HTM_H070A20_BYTES) {
        return SF_ERR_INVALID_ARG;
    }
    static _Alignas(64) uint32_t lines[2][SF_HTM_H070A20_WIDTH];
    const sf_lcdc_dpi_config_t config = {
        .clock_hz = 48000000,
        .width = SF_HTM_H070A20_WIDTH,
        .height = SF_HTM_H070A20_HEIGHT,
        .hsync = 24,
        .hbp = 136,
        .hfp = 160,
        .vsync = 3,
        .vbp = 21,
        .vfp = 12,
        .invert_pclk = true,
        .invert_hsync = true,
        .invert_vsync = true,
        .pixels = pixels,
        .pixels2 = pixels2,
        .lines = {lines[0], lines[1]},
    };
    return sf_lcdc_dpi_open(controller, &config, out);
}
