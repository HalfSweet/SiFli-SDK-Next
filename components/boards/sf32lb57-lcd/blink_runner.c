#include "components/app_entry/runner.h"
#include "components/boards/sf32lb57-lcd/runner_io.h"
#include "components/boards/sf32lb57-lcd/i2c.h"
#include "components/boards/sf32lb57-lcd/rgb.h"
#include "components/log/log.h"
#include "components/output/output.h"
#include <stdatomic.h>

static sf_i2c_bus_handle_t bus;
static sf32lb57_lcd_rgb_handle_t rgb;
/* Each output belongs to a single task. Different colors can run concurrently. */
static bool opened[SF32LB57_LCD_COLORS];
_Atomic uint32_t sf_verified_edges;

int sf_runner_start(void)
{
    int status = sf32lb57_lcd_runner_connect();
    if (status) {
        return status;
    }
    if (sf32lb57_lcd_i2c_open(&bus) != SF_OK) {
        return 3;
    }
    if (sf32lb57_lcd_rgb_open(bus, &rgb) != SF_OK) {
        return 4;
    }
    sf_log_write("AW9523 ID=23\n");
    return 0;
}

int sf_runner_finish(int status)
{
    if (rgb && sf32lb57_lcd_rgb_close(rgb) != SF_OK) {
        status = 5;
    } else if (bus && sf_i2c_close(bus) != SF_OK) {
        status = 5;
    }
    return sf32lb57_lcd_runner_report(status);
}

/* Output numbers preserve the P1.1 through P1.3 pulse trace convention. */
bool sf_output_open(uint32_t pin)
{
    if (pin < 1 || pin > SF32LB57_LCD_COLORS || opened[pin - 1]) {
        return false;
    }
    sf32lb57_lcd_color_t color = (sf32lb57_lcd_color_t)(pin - 1);
    opened[color] = sf32lb57_lcd_rgb_write(rgb, color, false) == SF_OK;
    return opened[color];
}

bool sf_output_write(uint32_t pin, bool high)
{
    return pin >= 1 && pin <= SF32LB57_LCD_COLORS && opened[pin - 1] &&
           sf32lb57_lcd_rgb_write(rgb, (sf32lb57_lcd_color_t)(pin - 1), high) == SF_OK;
}

bool sf_output_latch(uint32_t pin, bool *high)
{
    if (pin < 1 || pin > SF32LB57_LCD_COLORS ||
        sf32lb57_lcd_rgb_read(rgb, (sf32lb57_lcd_color_t)(pin - 1), high) != SF_OK) {
        return false;
    }
    atomic_fetch_add_explicit(&sf_verified_edges, 1, memory_order_relaxed);
    return true;
}
