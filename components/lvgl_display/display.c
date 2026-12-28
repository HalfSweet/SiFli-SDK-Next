#include "components/lvgl_display/display.h"

static lv_color_format_t color_format(sf_pixel_format_t format)
{
    switch (format) {
    case SF_PIXEL_RGB565:
        return LV_COLOR_FORMAT_RGB565;
    case SF_PIXEL_RGB888:
        return LV_COLOR_FORMAT_RGB888;
    case SF_PIXEL_ARGB8888:
        return LV_COLOR_FORMAT_ARGB8888;
    default:
        return LV_COLOR_FORMAT_UNKNOWN;
    }
}

static bool valid_buffers(const void *first, const void *second, size_t bytes)
{
    uintptr_t a = (uintptr_t)first, b = (uintptr_t)second;
    if (!first || !bytes || a % LV_DRAW_BUF_ALIGN || bytes - 1 > UINTPTR_MAX - a) {
        return false;
    }
    return !second || (!(b % LV_DRAW_BUF_ALIGN) && bytes - 1 <= UINTPTR_MAX - b &&
                       (a > b ? a - b : b - a) >= bytes);
}

static bool valid_config(const sf_display_t *out, const sf_lvgl_config_t *config,
                         lv_color_format_t format)
{
    uint32_t row = lv_draw_buf_width_to_stride(out->width, format);
    /* LVGL's draw buffer header has a 16-bit byte stride. */
    if (!row || row > UINT16_MAX) {
        return false;
    }
    if (out->mode == SF_DISPLAY_TRANSFER) {
        uint16_t x = out->transfer.align_x, y = out->transfer.align_y;
        return config && out->transfer.submit && (!x || !(out->width % x)) &&
               (!y || !(out->height % y)) && config->buffer_size / row >= (y ? y : 1u) &&
               config->buffer_size / row <= UINT16_MAX &&
               valid_buffers(config->buffer, config->buffer2, config->buffer_size);
    }
    if (out->mode == SF_DISPLAY_FRAMEBUFFER) {
        size_t stride = out->framebuffer.stride;
        return !config && stride >= row && stride <= UINT16_MAX &&
               (format == LV_COLOR_FORMAT_RGB888 || !(stride % lv_color_format_get_size(format))) &&
               (out->framebuffer.pixels2 != NULL) == (out->framebuffer.present != NULL) &&
               valid_buffers(out->framebuffer.pixels, out->framebuffer.pixels2,
                             stride * out->height);
    }
    return false;
}

static void align_area(lv_event_t *event)
{
    const sf_display_t *out = lv_event_get_user_data(event);
    lv_area_t *area = lv_event_get_invalidated_area(event);
    int32_t x = out->transfer.align_x, y = out->transfer.align_y;
    if (x > 1) {
        area->x1 = area->x1 / x * x;
        area->x2 = (area->x2 / x + 1) * x - 1;
    }
    if (y > 1) {
        area->y1 = area->y1 / y * y;
        area->y2 = (area->y2 / y + 1) * y - 1;
    }
}

static void bind_frames(sf_lvgl_display_t *ui)
{
    const sf_display_t *out = &ui->output;
    void *front = out->framebuffer.pixels;
    void *back = out->framebuffer.pixels2;
    size_t stride = out->framebuffer.stride;
    /* LVGL renders into its first buffer. Scanout starts on the front. */
    lv_display_set_buffers_with_stride(ui->display, back ? back : front, back ? front : NULL,
                                       stride * out->height, stride, LV_DISPLAY_RENDER_MODE_DIRECT);
}

static void complete(void *user, sf_err_t result)
{
    sf_lvgl_display_t *ui = user;
    __atomic_store_n(&ui->result, result, __ATOMIC_RELEASE);
}

sf_err_t sf_lvgl_display_wait(sf_lvgl_display_t *ui)
{
    if (!ui || !ui->display) {
        return SF_ERR_INVALID_STATE;
    }
    sf_display_t *out = &ui->output;
    if (ui->pending) {
        sf_err_t status = out->wait ? out->wait(out->context) : SF_OK;
        sf_err_t result = __atomic_load_n(&ui->result, __ATOMIC_ACQUIRE);
        ui->pending = false;
        ui->error = result == SF_OK ? status : result;
        if (result == SF_OK && out->mode == SF_DISPLAY_FRAMEBUFFER) {
            void *old = out->framebuffer.pixels;
            out->framebuffer.pixels = out->framebuffer.pixels2;
            out->framebuffer.pixels2 = old;
        }
    }
    if (ui->error != SF_OK && out->mode == SF_DISPLAY_FRAMEBUFFER) {
        /* LVGL swaps after the final flush even if present was rejected.
         * Restore the writable back before LVGL synchronizes dirty areas. */
        bind_frames(ui);
    }
    lv_display_flush_ready(ui->display);
    return ui->error;
}

static void wait_for_flush(lv_display_t *display)
{
    sf_lvgl_display_wait(lv_display_get_driver_data(display));
}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *data)
{
    sf_lvgl_display_t *ui = lv_display_get_driver_data(display);
    const sf_display_t *out = &ui->output;
    if (out->mode == SF_DISPLAY_FRAMEBUFFER) {
        __atomic_thread_fence(__ATOMIC_RELEASE);
        if (!out->framebuffer.present || !lv_display_flush_is_last(display)) {
            lv_display_flush_ready(display);
            return;
        }
    }
    if (ui->error == SF_OK) {
        ui->result = SF_ERR_INVALID_STATE;
        if (out->mode == SF_DISPLAY_TRANSFER) {
            sf_rect_t rect = {area->x1, area->y1, lv_area_get_width(area),
                              lv_area_get_height(area)};
            ui->error = out->transfer.submit(out->context, &rect, data, complete, ui);
        } else {
            ui->error = out->framebuffer.present(out->context, data, complete, ui);
        }
        ui->pending = ui->error == SF_OK;
    }
    /* Defer every page flip until after LVGL has swapped its buffer indices.
     * A synchronous strip can be released immediately. */
    if (out->mode == SF_DISPLAY_TRANSFER && (!ui->pending || !out->wait)) {
        sf_lvgl_display_wait(ui);
    }
}

static void on_delete(lv_event_t *event)
{
    sf_lvgl_display_t *ui = lv_event_get_user_data(event);
    sf_lvgl_display_wait(ui);
    ui->display = NULL;
}

sf_err_t sf_lvgl_display_open(const sf_display_t *output, const sf_lvgl_config_t *config,
                              sf_lvgl_display_t *ui)
{
    if (!ui || !output || !output->width || !output->height) {
        return SF_ERR_INVALID_ARG;
    }
    if (!lv_is_initialized()) {
        return SF_ERR_INVALID_STATE;
    }
    if (ui->display) {
        return SF_ERR_BUSY;
    }
    lv_color_format_t format = color_format(output->format);
    if (format == LV_COLOR_FORMAT_UNKNOWN) {
        return SF_ERR_NOT_SUPPORTED;
    }
    if (!valid_config(output, config, format)) {
        return SF_ERR_INVALID_ARG;
    }
    lv_display_t *display = lv_display_create(output->width, output->height);
    if (!display) {
        return SF_ERR_NO_MEM;
    }
    *ui = (sf_lvgl_display_t){.display = display, .output = *output};
    lv_display_set_driver_data(display, ui);
    lv_display_add_event_cb(display, on_delete, LV_EVENT_DELETE, ui);
    lv_display_set_color_format(display, format);
    if (output->mode == SF_DISPLAY_TRANSFER) {
        if (output->transfer.align_x > 1 || output->transfer.align_y > 1) {
            lv_display_add_event_cb(display, align_area, LV_EVENT_INVALIDATE_AREA, &ui->output);
        }
        lv_display_set_buffers(display, config->buffer, config->buffer2, config->buffer_size,
                               LV_DISPLAY_RENDER_MODE_PARTIAL);
    } else {
        bind_frames(ui);
    }
    lv_display_set_flush_cb(display, flush);
    lv_display_set_flush_wait_cb(display, wait_for_flush);
    return SF_OK;
}

sf_err_t sf_lvgl_display_retry(sf_lvgl_display_t *ui)
{
    if (!ui || !ui->display) {
        return SF_ERR_INVALID_STATE;
    }
    sf_lvgl_display_wait(ui);
    ui->error = SF_OK;
    lv_obj_invalidate(lv_display_get_screen_active(ui->display));
    return SF_OK;
}

void sf_lvgl_display_close(sf_lvgl_display_t *ui)
{
    if (ui && ui->display) {
        lv_display_delete(ui->display);
    }
}
