#include "components/lvgl_demo/demo.h"

/* Use native LVGL draw tasks so a partial refresh never needs a background bitmap. */
static void disc(lv_layer_t *layer, int x, int y, int r, uint32_t color, lv_opa_t opacity)
{
    lv_draw_rect_dsc_t draw;
    lv_draw_rect_dsc_init(&draw);
    draw.bg_color = lv_color_hex(color);
    draw.bg_opa = opacity;
    draw.radius = LV_RADIUS_CIRCLE;
    lv_area_t rect = {x - r, y - r, x + r - 1, y + r - 1};
    lv_draw_rect(layer, &draw, &rect);
}

static void triangle(lv_layer_t *layer, int x, int y, int x2, int y2, int x3, int y3,
                     uint32_t color)
{
    lv_draw_triangle_dsc_t draw;
    lv_draw_triangle_dsc_init(&draw);
    draw.color = lv_color_hex(color);
    draw.p[0] = (lv_point_precise_t){x, y};
    draw.p[1] = (lv_point_precise_t){x2, y2};
    draw.p[2] = (lv_point_precise_t){x3, y3};
    lv_draw_triangle(layer, &draw);
}

static void stroke(lv_layer_t *layer, int x, int y, int right, int bottom, int width,
                   uint32_t color)
{
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.p1 = (lv_point_precise_t){x, y};
    line.p2 = (lv_point_precise_t){right, bottom};
    line.color = lv_color_hex(color);
    line.width = width;
    line.round_start = line.round_end = 1;
    lv_draw_line(layer, &line);
}

static void landscape(lv_event_t *event)
{
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_obj_t *screen = lv_event_get_target_obj(event);
    int w = lv_obj_get_width(screen), h = lv_obj_get_height(screen);
    int horizon = h * 54 / 100, base = h - 160;
    bool wide = w > h;
    int margin = wide ? 60 : 30;
    int sun_x = w * 66 / 100, sun_y = h * 36 / 100, r = h / 10;

    lv_draw_rect_dsc_t sky;
    lv_draw_rect_dsc_init(&sky);
    sky.bg_grad.dir = LV_GRAD_DIR_VER;
    sky.bg_grad.stops_count = 2;
    sky.bg_grad.stops[0] = (lv_grad_stop_t){.color = lv_color_hex(0x24265c), .opa = 255, .frac = 0};
    sky.bg_grad.stops[1] =
        (lv_grad_stop_t){.color = lv_color_hex(0xff9776), .opa = 255, .frac = 255};
    lv_area_t area = {0, 0, w - 1, horizon};
    lv_draw_rect(layer, &sky, &area);

    for (unsigned i = 0; i < 26; ++i) {
        int x = (i * 137 + 23) % w, y = (i * i * 7 + 65) % (h / 4);
        if (y > 53)
            disc(layer, x, y, i % 4 ? 1 : 2, 0xffebbf, LV_OPA_70);
    }
    disc(layer, sun_x, sun_y, r * 17 / 10, 0xffbd80, LV_OPA_10);
    disc(layer, sun_x, sun_y, r * 13 / 10, 0xffbe79, LV_OPA_20);
    disc(layer, sun_x, sun_y, r, 0xffde97, LV_OPA_COVER);

    /* Each peak has a lit and a shaded face. The foreground hides the base. */
    static const int peaks[][3] = {{-15, 9, 34}, {12, 37, 76}, {46, 59, 83}, {60, 86, 112}};
    for (int i = 0; i < 4; ++i) {
        int left = w * peaks[i][0] / 100, top = w * peaks[i][1] / 100,
            right = w * peaks[i][2] / 100;
        int y = h * (i == 1 ? 31 : i == 3 ? 34 : 41) / 100;
        int split = top - (top - left) / 3;
        triangle(layer, left, horizon, top, y, split + 1, horizon, 0x59436c);
        triangle(layer, split, horizon, top, y, right, horizon, 0x936080);
    }
    triangle(layer, -w / 4, horizon, 0, h * 37 / 100, w * 52 / 100, horizon, 0x393565);
    triangle(layer, w * 57 / 100, horizon, w, h * 41 / 100, w + w / 4, horizon, 0x393565);

    area.y1 = horizon;
    area.y2 = base - 1;
    sky.bg_grad.stops[0].color = lv_color_hex(0xd57880);
    sky.bg_grad.stops[1].color = lv_color_hex(0x272551);
    lv_draw_rect(layer, &sky, &area);
    for (int i = 0; i < 9; ++i) {
        int y = horizon + 3 + (base - horizon) * i / 10;
        int x = sun_x + (i % 3 - 1) * r / 4;
        int len = r * (10 - i) / 10;
        stroke(layer, x - len, y, x + len, y, 2, 0xffc389);
    }
    triangle(layer, -w / 3, base, 0, h * 46 / 100, w * 6 / 10, base, 0x26254c);
    triangle(layer, w * 52 / 100, base, w, h * 48 / 100, w + w / 3, base, 0x26254c);
    triangle(layer, -w / 3, base, 0, base - h / 10, w * 67 / 100, base, 0x10172d);
    triangle(layer, w * 36 / 100, base, w, base - h / 12, w + w / 3, base, 0x10172d);
    /* A peak mark and a small brightness icon. */
    triangle(layer, margin, 40, margin + 11, 20, margin + 22, 40, 0xffba78);
    triangle(layer, margin + 15, 40, margin + 23, 26, margin + 31, 40, 0xffe5b7);
    int sx = margin + 12, sy = base + 40;
    disc(layer, sx, sy, 6, 0xffba78, LV_OPA_COVER);
    for (int i = 0; i < 360; i += 45) {
        int dx = lv_trigo_cos(i), dy = lv_trigo_sin(i);
        stroke(layer, sx + dx * 9 / 32767, sy + dy * 9 / 32767, sx + dx * 12 / 32767,
               sy + dy * 12 / 32767, 2, 0xffba78);
    }
    static const uint32_t swatches[] = {0xff746d, 0xffbc70, 0xffdf96, 0x68d6b3, 0x76adff, 0xc291ee};
    for (int i = 0; i < 6; ++i)
        disc(layer, w - margin - 5 - (5 - i) * 17, h - 38, 5, swatches[i], LV_OPA_COVER);
}

static lv_obj_t *label(lv_obj_t *screen, const char *text, const lv_font_t *font, lv_align_t align,
                       int x, int y, uint32_t color)
{
    lv_obj_t *obj = lv_label_create(screen);
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_label_set_text_static(obj, text);
    lv_obj_align(obj, align, x, y);
    return obj;
}

sf_lvgl_demo_t sf_lvgl_demo_create(lv_display_t *display, const char *interface_name)
{
    lv_obj_t *screen = lv_display_get_screen_active(display);
    int w = lv_display_get_horizontal_resolution(display);
    int h = lv_display_get_vertical_resolution(display);
    bool wide = w > h;
    int margin = wide ? 60 : 30;
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x10172d), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(screen, landscape, LV_EVENT_DRAW_MAIN, NULL);
    const lv_font_t *small = &lv_font_montserrat_14, *big = &lv_font_montserrat_28;
    label(screen, "SiFli", small, LV_ALIGN_TOP_LEFT, margin + 40, 22, 0xffffff);
    lv_obj_t *version = label(screen, "", small, LV_ALIGN_TOP_RIGHT, -margin, 22, 0xfff5ee);
    lv_label_set_text_fmt(version, "SF32LB57   /   LVGL %d.%d", lv_version_major(),
                          lv_version_minor());
    label(screen, "Brightness", big, LV_ALIGN_BOTTOM_LEFT, margin + 38, -103, 0xffffff);
    lv_obj_t *value = label(screen, "0%", big, LV_ALIGN_BOTTOM_RIGHT, -margin, -103, 0xffba78);
    lv_obj_t *details = label(screen, "", small, LV_ALIGN_BOTTOM_LEFT, margin, -29, 0xafbdd8);
    lv_label_set_text_fmt(details, "%s    %d x %d    RGB565", interface_name, w, h);

    lv_obj_t *bar = lv_bar_create(screen);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, w - 2 * margin, 12);
    lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, -73);
    lv_obj_set_style_radius(bar, 6, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x343d59), 0);
    lv_obj_set_style_radius(bar, 6, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    /* A solid fill avoids an additional full-width ARGB mask layer. */
    lv_obj_set_style_bg_color(bar, lv_color_hex(0xffaa6a), LV_PART_INDICATOR);
    return (sf_lvgl_demo_t){.bar = bar, .value = value};
}

void sf_lvgl_demo_level(sf_lvgl_demo_t *view, unsigned percent)
{
    lv_bar_set_value(view->bar, percent, LV_ANIM_OFF);
    lv_label_set_text_fmt(view->value, "%u%%", percent);
}
