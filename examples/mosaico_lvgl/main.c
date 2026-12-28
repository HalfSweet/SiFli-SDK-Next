#include "components/clock/clock.h"
#include "components/boards/sf32lb57-lcd/runner.h"
#include "components/boards/mosaico/display.h"
#include "components/boards/mosaico/i2c.h"
#include "components/lvgl_display/display.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>

enum { RUN_MS = 15000, SWEEP_MS = 3000, FRAME_MS = 16, BRIGHTNESS = 35 };

/* Draw into one 20-row strip while LCDC reads the other. */
static _Alignas(4) uint16_t strip[2][SF_MOSAICO_WIDTH * 20];
static unsigned frames;

/* LVGL needs more stack than the 2 KiB of the application task. */
static StackType_t ui_stack[2048];
static StaticTask_t ui_task;

static uint32_t now_ms(void)
{
    return pdTICKS_TO_MS(xTaskGetTickCount());
}

/* LVGL sends the event only for a refresh that draws. */
static void count_frame(lv_event_t *event)
{
    (void)event;
    ++frames;
}

static void set_level(void *arc, int32_t level)
{
    lv_arc_set_value(arc, level);
    lv_label_set_text_fmt(lv_obj_get_user_data(arc), "%d%%", (int)level);
}

static lv_obj_t *text(lv_obj_t *parent, const char *content, const lv_font_t *font, uint32_t color,
                      int y)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_label_set_text(label, content);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, y);
    return label;
}

/* Everything stays inside a circle, so a round panel hides nothing. */
static void create_view(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x0b1020), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *arc = lv_arc_create(screen);
    lv_obj_set_size(arc, 420, 420);
    lv_obj_center(arc);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(arc, 22, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 22, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x1d2a4a), LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x5ec8ff), LV_PART_INDICATOR);

    text(screen, "Mosaico", &lv_font_montserrat_28, 0xffffff, -80);
    lv_obj_set_user_data(arc, text(screen, "0%", &lv_font_montserrat_28, 0x5ec8ff, -10));
    text(screen, "SiFli SDK Next", &lv_font_montserrat_20, 0x9fb0d0, 60);

    /* Red, green and blue from left to right show a wrong byte or color order. */
    static const uint32_t colors[] = {0xff0000, 0x00ff00, 0x0000ff};
    for (int i = 0; i < 3; ++i) {
        lv_obj_t *dot = lv_obj_create(screen);
        lv_obj_set_size(dot, 24, 24);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, lv_color_hex(colors[i]), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_align(dot, LV_ALIGN_CENTER, (i - 1) * 44, 110);
    }

    lv_anim_t sweep;
    lv_anim_init(&sweep);
    lv_anim_set_var(&sweep, arc);
    lv_anim_set_exec_cb(&sweep, set_level);
    lv_anim_set_values(&sweep, 0, 100);
    lv_anim_set_duration(&sweep, SWEEP_MS);
    lv_anim_set_playback_duration(&sweep, SWEEP_MS);
    lv_anim_set_repeat_count(&sweep, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&sweep);
}

static sf_err_t show(sf_co5300_handle_t panel)
{
    const sf_display_t display = sf_co5300_display(panel);
    const sf_lvgl_config_t config = {
        .buffer = strip[0],
        .buffer2 = strip[1],
        .buffer_size = sizeof(strip[0]),
    };
    sf_lvgl_display_t ui = {0};
    sf_err_t err = sf_lvgl_display_open(&display, &config, &ui);
    if (err != SF_OK) {
        return err;
    }
    /* Both timers run at 33 ms by default. */
    lv_timer_set_period(lv_display_get_refr_timer(ui.display), FRAME_MS);
    lv_timer_set_period(lv_anim_get_timer(), FRAME_MS);
    create_view(lv_display_get_screen_active(ui.display));
    lv_display_add_event_cb(ui.display, count_frame, LV_EVENT_RENDER_READY, NULL);

    /* Send the first frame before the panel lights up. */
    lv_refr_now(ui.display);
    err = sf_lvgl_display_wait(&ui);
    if (err == SF_OK) {
        err = sf_co5300_set_brightness(panel, BRIGHTNESS);
    }
    do {
        const uint32_t start = now_ms();
        frames = 0;
        while (err == SF_OK && now_ms() - start < RUN_MS) {
            const uint32_t idle = lv_timer_handler();
            err = ui.error;
            sf_sleep_ms(LV_CLAMP(1, idle, 10));
        }
        char line[48];
        snprintf(line, sizeof(line), "%u frames in %lu ms\r\n", frames,
                 (unsigned long)(now_ms() - start));
        sf_uart_write_string(sf32lb57_lcd_runner_console(), line, 50);
    } while (err == SF_OK && RUN_FOREVER);
    sf_err_t waited = sf_lvgl_display_wait(&ui);
    sf_lvgl_display_close(&ui);
    return err == SF_OK ? waited : err;
}

static sf_err_t run(void)
{
    sf_i2c_bus_handle_t bus;
    sf_err_t err = sf_mosaico_i2c_open(&bus);
    if (err != SF_OK) {
        return err;
    }
    sf_co5300_handle_t panel;
    err = sf_mosaico_display_open(bus, &panel);
    if (err == SF_OK) {
        lv_init();
        lv_tick_set_cb(now_ms);
        err = show(panel);
        lv_deinit();
        sf_err_t close = sf_mosaico_display_close(panel);
        if (close != SF_OK) {
            return close;
        }
    }
    sf_err_t close = sf_i2c_close(bus);
    return err == SF_OK ? close : err;
}

static void ui_main(void *parent)
{
    const sf_err_t err = run();
    xTaskNotify(parent, (uint32_t)err, eSetValueWithOverwrite);
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

int sf_app_main(void)
{
    sf_err_t err = sf_clock_set_hclk(240000000);
    if (err != SF_OK) {
        return err;
    }
    uint32_t result;
    xTaskCreateStatic(ui_main, "ui", sizeof(ui_stack) / sizeof(ui_stack[0]),
                      xTaskGetCurrentTaskHandle(), tskIDLE_PRIORITY + 1, ui_stack, &ui_task);
    xTaskNotifyWait(0, 0, &result, portMAX_DELAY);
    return (int)result;
}
