#include "components/co5300/co5300.h"
#include "components/driver/port.h"
#include "components/runtime/time.h"

struct sf_co5300_module {
    uint16_t width, height;
    uint16_t sleep_out_ms;
    bool sleep_out_first; /* Leave sleep before the register setup. */
    bool write_only;      /* The module does not answer reads, so there is no ID check. */
    uint8_t count;
    const uint8_t (*setup)[2]; /* Register and value. */
};

/* Page keys, quad SPI, RGB565 and brightness control. TE stays disabled, since
 * this path does not use a TE input. */
static const uint8_t sflcm1p85[][2] = {
    {0xfe, 0x20}, {0xf4, 0x5a}, {0xf5, 0x59}, {0xfe, 0x20}, {0xf4, 0xa5}, {0xf5, 0xa5},
    {0xfe, 0x00}, {0xc4, 0x80}, {0x3a, 0x55}, {0x53, 0x20}, {0x63, 0xff}, {0x51, 0},
};

const sf_co5300_module_t sf_co5300_sflcm1p85 = {
    .width = SF_SFLCM1P85_WIDTH,
    .height = SF_SFLCM1P85_HEIGHT,
    .sleep_out_ms = 121,
    .setup = sflcm1p85,
    .count = sizeof(sflcm1p85) / sizeof(sflcm1p85[0]),
};

/* The sequence of the vendor driver for this module. 0x36 rotates by 180 degrees. */
static const uint8_t h0214f002[][2] = {
    {0xfe, 0x20}, {0x19, 0x10}, {0x1c, 0xa0}, {0xfe, 0x00}, {0xc4, 0x80},
    {0x3a, 0x55}, {0x53, 0x20}, {0x63, 0xff}, {0x36, 0xc0}, {0x51, 0},
};

const sf_co5300_module_t sf_co5300_h0214f002 = {
    .width = SF_H0214F002_WIDTH,
    .height = SF_H0214F002_HEIGHT,
    .sleep_out_ms = 600,
    .sleep_out_first = true,
    .write_only = true,
    .setup = h0214f002,
    .count = sizeof(h0214f002) / sizeof(h0214f002[0]),
};

struct sf_co5300 {
    sf_driver_port_t port;
    const sf_co5300_module_t *type;
    sf_lcdc_handle_t lcd;
    bool closing;
};

static struct sf_co5300 module;

static sf_err_t command(sf_lcdc_handle_t lcd, uint8_t reg, const uint8_t *data, size_t size)
{
    return sf_lcdc_write(lcd, 0x02000000u | ((uint32_t)reg << 8), data, size);
}

static sf_err_t window(sf_lcdc_handle_t lcd, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    uint16_t right = x + w - 1, bottom = y + h - 1;
    const uint8_t col[] = {x >> 8, x, right >> 8, right};
    const uint8_t row[] = {y >> 8, y, bottom >> 8, bottom};
    sf_err_t err = command(lcd, 0x2a, col, sizeof(col));
    return err == SF_OK ? command(lcd, 0x2b, row, sizeof(row)) : err;
}

static sf_err_t sleep_out(sf_lcdc_handle_t lcd, const sf_co5300_module_t *type)
{
    sf_err_t err = command(lcd, 0x11, NULL, 0);
    if (err == SF_OK) {
        sf_sleep_ms(type->sleep_out_ms);
    }
    return err;
}

static sf_err_t initialize(sf_lcdc_handle_t lcd, const sf_co5300_module_t *type)
{
    sf_err_t err = SF_OK;
    if (!type->write_only) {
        uint8_t id[3];
        err = sf_lcdc_read(lcd, 0x03000400u, id, sizeof(id));
        if (err == SF_OK && (id[0] != 0x33 || id[1] != 0x11 || id[2] != 0)) {
            err = SF_ERR_NOT_SUPPORTED;
        }
        if (err != SF_OK) {
            return err;
        }
    }
    if (type->sleep_out_first) {
        err = sleep_out(lcd, type);
    }
    for (unsigned i = 0; err == SF_OK && i < type->count; ++i) {
        err = command(lcd, type->setup[i][0], &type->setup[i][1], 1);
    }
    if (err == SF_OK) {
        err = window(lcd, 0, 0, type->width, type->height);
    }
    if (err == SF_OK && !type->sleep_out_first) {
        err = sleep_out(lcd, type);
    }
    if (err == SF_OK) {
        err = command(lcd, 0x29, NULL, 0);
        sf_sleep_ms(71);
    }
    return err;
}

sf_err_t sf_co5300_open(sf_lcdc_handle_t lcd, const sf_co5300_module_t *type,
                        sf_co5300_handle_t *out)
{
    if (!lcd || !type || !out) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_driver_port_claim(&module.port, 1);
    if (err != SF_OK) {
        return err;
    }
    err = initialize(lcd, type);
    if (err != SF_OK) {
        sf_driver_port_release(&module.port);
        return err;
    }
    module.lcd = lcd;
    module.type = type;
    module.closing = false;
    *out = &module;
    return SF_OK;
}

static sf_err_t lock(sf_co5300_handle_t panel)
{
    if (panel != &module) {
        return SF_ERR_INVALID_ARG;
    }
    return panel->closing ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&panel->port, 50);
}

static sf_err_t write_area(sf_co5300_handle_t panel, const sf_rect_t *area, const uint16_t *pixels,
                           sf_display_done_t done, void *user)
{
    uint16_t x = area->x, y = area->y, width = area->width, height = area->height;
    if (!pixels || ((uintptr_t)pixels & 3u) || !width || !height ||
        ((x | y | width | height) & 1u)) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(panel);
    if (err == SF_OK && (x + width > panel->type->width || y + height > panel->type->height)) {
        sf_driver_port_unlock(&panel->port);
        return SF_ERR_INVALID_ARG;
    }
    if (err == SF_OK) {
        err = window(panel->lcd, x, y, width, height);
        if (err == SF_OK) {
            err = done ? sf_lcdc_write_rgb565_async(panel->lcd, 0x32002c00u, pixels, width, height,
                                                    done, user)
                       : sf_lcdc_write_rgb565(panel->lcd, 0x32002c00u, pixels, width, height);
        }
        sf_driver_port_unlock(&panel->port);
    }
    return err;
}

sf_err_t sf_co5300_write(sf_co5300_handle_t panel, uint16_t x, uint16_t y, uint16_t width,
                         uint16_t height, const uint16_t *pixels)
{
    sf_rect_t area = {x, y, width, height};
    return write_area(panel, &area, pixels, NULL, NULL);
}

static sf_err_t submit(void *context, const sf_rect_t *area, const void *pixels,
                       sf_display_done_t done, void *user)
{
    return area && done ? write_area(context, area, pixels, done, user) : SF_ERR_INVALID_ARG;
}

static sf_err_t wait_transfer(void *context)
{
    sf_co5300_handle_t panel = context;
    if (panel != &module || !panel->lcd) {
        return SF_ERR_INVALID_STATE;
    }
    return sf_lcdc_wait(panel->lcd);
}

sf_display_t sf_co5300_display(sf_co5300_handle_t panel)
{
    if (panel != &module || !panel->lcd || panel->closing) {
        return (sf_display_t){0};
    }
    return (sf_display_t){
        .width = panel->type->width,
        .height = panel->type->height,
        .format = SF_PIXEL_RGB565,
        .mode = SF_DISPLAY_TRANSFER,
        .context = panel,
        .wait = wait_transfer,
        .transfer = {.align_x = 2, .align_y = 2, .submit = submit},
    };
}

sf_err_t sf_co5300_set_brightness(sf_co5300_handle_t panel, unsigned percent)
{
    if (percent > 100) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(panel);
    if (err == SF_OK) {
        uint8_t value = (percent * 255 + 50) / 100;
        err = command(panel->lcd, 0x51, &value, 1);
        sf_driver_port_unlock(&panel->port);
    }
    return err;
}

sf_err_t sf_co5300_close(sf_co5300_handle_t panel)
{
    if (panel != &module || !panel->lcd) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err = sf_driver_port_lock(&panel->port, 0);
    if (err != SF_OK) {
        return err;
    }
    err = command(panel->lcd, 0x28, NULL, 0);
    if (err != SF_ERR_BUSY) {
        panel->closing = true;
    }
    if (err == SF_OK) {
        sf_sleep_ms(21);
        err = command(panel->lcd, 0x10, NULL, 0);
        sf_sleep_ms(121);
    }
    sf_driver_port_unlock(&panel->port);
    if (err == SF_OK) {
        panel->lcd = NULL;
        sf_driver_port_release(&panel->port);
    }
    return err;
}
