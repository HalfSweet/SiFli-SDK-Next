#include "components/boards/sf32lb57-lcd/rgb.h"
#include "components/boards/sf32lb57-lcd/expander.h"

struct sf32lb57_lcd_rgb {
    sf32lb57_lcd_expander_t outputs;
};

static struct sf32lb57_lcd_rgb lamp;
static const uint8_t masks[SF32LB57_LCD_COLORS] = {
    [SF32LB57_LCD_RED] = 1u << 1,
    [SF32LB57_LCD_GREEN] = 1u << 2,
    [SF32LB57_LCD_BLUE] = 1u << 3,
};

sf_err_t sf32lb57_lcd_rgb_open(sf_i2c_bus_handle_t bus, sf32lb57_lcd_rgb_handle_t *out)
{
    if (!out) {
        return SF_ERR_INVALID_ARG;
    }
    uint8_t mask = masks[SF32LB57_LCD_RED] | masks[SF32LB57_LCD_GREEN] | masks[SF32LB57_LCD_BLUE];
    sf_err_t err = sf32lb57_lcd_expander_open(&lamp.outputs, bus, SF_AW9523_PORT1, mask);
    if (err == SF_OK) {
        *out = &lamp;
    }
    return err;
}

sf_err_t sf32lb57_lcd_rgb_write(sf32lb57_lcd_rgb_handle_t rgb, sf32lb57_lcd_color_t color, bool on)
{
    if (rgb != &lamp || (unsigned)color >= SF32LB57_LCD_COLORS) {
        return SF_ERR_INVALID_ARG;
    }
    return sf32lb57_lcd_expander_write(&rgb->outputs, masks[color], !on);
}

sf_err_t sf32lb57_lcd_rgb_read(sf32lb57_lcd_rgb_handle_t rgb, sf32lb57_lcd_color_t color, bool *on)
{
    if (rgb != &lamp || (unsigned)color >= SF32LB57_LCD_COLORS || !on) {
        return SF_ERR_INVALID_ARG;
    }
    bool high;
    sf_err_t err = sf32lb57_lcd_expander_read(&rgb->outputs, masks[color], &high);
    if (err == SF_OK) {
        *on = !high;
    }
    return err;
}

sf_err_t sf32lb57_lcd_rgb_close(sf32lb57_lcd_rgb_handle_t rgb)
{
    return rgb == &lamp ? sf32lb57_lcd_expander_close(&rgb->outputs) : SF_ERR_INVALID_STATE;
}
