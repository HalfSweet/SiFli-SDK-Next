/* The host renderer exercises the SDK default without a firmware image transition. */
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            exit(EXIT_FAILURE);                                                                    \
        }                                                                                          \
    } while (0)

_Static_assert(LV_COLOR_DEPTH == 16 && LV_MEM_SIZE == 64 * 1024, "SDK memory and color defaults");
_Static_assert(LV_USE_OS == LV_OS_NONE && LV_USE_THEME_SIMPLE && !LV_USE_THEME_DEFAULT,
               "SDK runtime and theme defaults");

enum { WIDTH = 128, HEIGHT = 80, ROWS = 7, RED = 0xf800, BLUE = 0x001f };
static _Alignas(4) uint16_t strip[ROWS * WIDTH];
static uint16_t frame[HEIGHT][WIDTH];
static unsigned flushes, frames;

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    CHECK(pixels == (uint8_t *)strip);
    CHECK(0 <= area->x1 && area->x1 <= area->x2 && area->x2 < WIDTH);
    CHECK(0 <= area->y1 && area->y1 <= area->y2 && area->y2 < HEIGHT);
    size_t bytes = lv_area_get_width(area) * sizeof(uint16_t);
    CHECK(bytes * lv_area_get_height(area) <= sizeof(strip));
    for (int y = area->y1; y <= area->y2; ++y) {
        memcpy(&frame[y][area->x1], pixels, bytes);
        pixels += bytes;
    }
    ++flushes;
    frames += lv_display_flush_is_last(display);
    lv_display_flush_ready(display);
}

int main(void)
{
    lv_init();
    lv_display_t *display = lv_display_create(WIDTH, HEIGHT);
    CHECK(display && lv_display_get_color_format(display) == LV_COLOR_FORMAT_RGB565);
    CHECK(lv_theme_simple_is_inited() && lv_display_get_theme(display) == lv_theme_simple_get());
    lv_display_set_buffers(display, strip, NULL, sizeof(strip), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x0000ff), 0);
    lv_obj_t *box = lv_obj_create(screen);
    lv_obj_remove_style_all(box);
    lv_obj_set_pos(box, 5, 3);
    lv_obj_set_size(box, 23, 19);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(0xff0000), 0);
    lv_refr_now(display);
    CHECK(frames == 1 && flushes > 1);
    for (int y = 0; y < HEIGHT; ++y) {
        for (int x = 0; x < WIDTH; ++x) {
            bool inside = x >= 5 && x < 28 && y >= 3 && y < 22;
            CHECK(frame[y][x] == (inside ? RED : BLUE));
        }
    }

    const lv_font_t *fonts[] = {&lv_font_montserrat_14, &lv_font_montserrat_20,
                                &lv_font_montserrat_28, &lv_font_montserrat_36,
                                &lv_font_montserrat_48};
    lv_obj_t *label = lv_label_create(screen);
    lv_label_set_text_static(label, "LV");
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_center(label);
    unsigned previous = 0;
    for (size_t i = 0; i < sizeof(fonts) / sizeof(*fonts); ++i) {
        lv_obj_set_style_text_font(label, fonts[i], 0);
        lv_refr_now(display);
        CHECK(frames == i + 2);
        unsigned ink = 0;
        for (int y = 0; y < HEIGHT; ++y) {
            for (int x = 0; x < WIDTH; ++x) {
                ink += frame[y][x] != BLUE && frame[y][x] != RED;
            }
        }
        CHECK(ink > previous);
        previous = ink;
    }
    /* Horizontal gradients always use an intermediate RGB888 source. */
    lv_obj_set_style_bg_grad_color(box, lv_color_hex(0x00ff00), 0);
    lv_obj_set_style_bg_grad_dir(box, LV_GRAD_DIR_HOR, 0);
    lv_refr_now(display);
    CHECK((frame[9][6] >> 11) > 25);
    CHECK(((frame[9][26] >> 5) & 63) > 50);
    lv_display_delete(display);
    CHECK(lv_mem_test() == LV_RESULT_OK);
    lv_deinit();
    return 0;
}
