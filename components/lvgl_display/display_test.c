#include "components/lvgl_display/display.h"
#include <assert.h>
#include <string.h>

enum { WIDTH = 68, HEIGHT = 42, PITCH = WIDTH + 4, ROWS = 5 };
enum { RED = 0xf800, GREEN = 0x07e0, BLUE = 0x001f };
static _Alignas(4) uint16_t strips[2][WIDTH * ROWS];
typedef uint16_t frame_t[HEIGHT][PITCH];
static _Alignas(4) frame_t frames[2];

typedef struct {
    sf_display_done_t done;
    void *user;
    const uint16_t *pixels;
    sf_rect_t rect;
    unsigned attempts, completed, count;
    bool reject, fail, check_overlap, early;
    unsigned front;
} sink_t;

static void finish(sink_t *sink)
{
    assert(sink->done);
    sf_display_done_t done = sink->done;
    sink->done = NULL;
    ++sink->completed;
    done(sink->user, sink->fail ? SF_ERR_TIMEOUT : SF_OK);
}

static sf_err_t drain_strip(void *context)
{
    sink_t *sink = context;
    if (!sink->done) {
        return SF_OK;
    }
    if (sink->check_overlap && sink->completed == 0) {
        /* The next strip has been drawn while the first is still borrowed. */
        assert(sink->pixels == strips[0] && strips[1][0] == GREEN);
    }
    sf_rect_t r = sink->rect;
    for (int row = 0; row < r.height; ++row) {
        memcpy(&frames[0][r.y + row][r.x], sink->pixels + row * r.width,
               r.width * sizeof(uint16_t));
    }
    sink->count += r.width * r.height;
    finish(sink);
    return sink->fail ? SF_ERR_TIMEOUT : SF_OK;
}

static sf_err_t submit(void *context, const sf_rect_t *r, const void *pixels,
                       sf_display_done_t done, void *user)
{
    sink_t *sink = context;
    assert(!sink->done && done && (pixels == strips[0] || pixels == strips[1]));
    assert(r->width && r->height && !((r->x | r->y | r->width | r->height) & 1));
    assert(r->x + r->width <= WIDTH && r->y + r->height <= HEIGHT);
    assert(r->width * r->height <= WIDTH * ROWS);
    ++sink->attempts;
    if (sink->reject) {
        return SF_ERR_BUSY;
    }
    sink->done = done;
    sink->user = user;
    sink->rect = *r;
    sink->pixels = pixels;
    if (sink->early) {
        drain_strip(context);
    }
    return SF_OK;
}

static sf_display_t transfer(sink_t *sink)
{
    return (sf_display_t){
        .width = WIDTH,
        .height = HEIGHT,
        .format = SF_PIXEL_RGB565,
        .mode = SF_DISPLAY_TRANSFER,
        .context = sink,
        .wait = drain_strip,
        .transfer = {.align_x = 2, .align_y = 2, .submit = submit},
    };
}

static const sf_lvgl_config_t config = {
    .buffer = strips[0],
    .buffer2 = strips[1],
    .buffer_size = sizeof(strips[0]),
};

static void paint(sf_lvgl_display_t *ui, uint32_t rgb)
{
    lv_obj_set_style_bg_color(lv_display_get_screen_active(ui->display), lv_color_hex(rgb), 0);
    lv_refr_now(ui->display);
}

static void test_transfer(void)
{
    sink_t sink = {.check_overlap = true};
    sf_display_t output = transfer(&sink);
    sf_lvgl_display_t ui = {0};
    assert(sf_lvgl_display_open(&output, &config, &ui) == SF_OK);
    assert(sf_lvgl_display_open(&output, &config, &ui) == SF_ERR_BUSY);
    output = (sf_display_t){0}; /* The adapter owns a copy. */
    paint(&ui, 0x00ff00);
    assert(sink.attempts == 11 && sink.completed == 10 && sink.done);
    assert(sf_lvgl_display_wait(&ui) == SF_OK);
    assert(sink.count == WIDTH * HEIGHT && sink.completed == 11);
    assert(frames[0][0][0] == GREEN && frames[0][HEIGHT - 1][WIDTH - 1] == GREEN);
    sink.count = 0;
    lv_area_t last = {WIDTH - 1, HEIGHT - 1, WIDTH - 1, HEIGHT - 1};
    lv_obj_invalidate_area(lv_display_get_screen_active(ui.display), &last);
    lv_refr_now(ui.display);
    assert(sf_lvgl_display_wait(&ui) == SF_OK && sink.count == 4);

    sink.reject = true;
    unsigned before = sink.attempts;
    paint(&ui, 0x0000ff);
    assert(sf_lvgl_display_wait(&ui) == SF_ERR_BUSY && sink.attempts == before + 1);
    assert(!sink.done);
    sink.reject = false;
    sink.fail = true;
    assert(sf_lvgl_display_retry(&ui) == SF_OK);
    lv_refr_now(ui.display);
    assert(ui.error == SF_ERR_TIMEOUT && sink.attempts == before + 2);
    sink.fail = false;
    sink.count = 0;
    assert(sf_lvgl_display_retry(&ui) == SF_OK);
    lv_refr_now(ui.display);
    assert(sink.done);
    sf_lvgl_display_close(&ui);
    assert(!ui.display && !sink.done && sink.count == WIDTH * HEIGHT);
    assert(frames[0][0][0] == BLUE);
    assert(sf_lvgl_display_retry(&ui) == SF_ERR_INVALID_STATE);
    assert(sf_lvgl_display_wait(&ui) == SF_ERR_INVALID_STATE);

    /* A completion arriving before wait must preserve its error when idle. */
    output = transfer(&sink);
    sink.early = true;
    sink.fail = true;
    assert(sf_lvgl_display_open(&output, &config, &ui) == SF_OK);
    paint(&ui, 0xff0000);
    assert(sf_lvgl_display_wait(&ui) == SF_ERR_TIMEOUT);
    sf_lvgl_display_close(&ui);

    /* Inline completion, a single strip and independent axis alignment. */
    output.wait = NULL;
    output.transfer.align_x = 4;
    output.transfer.align_y = 6;
    sf_lvgl_config_t single = {.buffer = strips[0], .buffer_size = sizeof(strips[0])};
    assert(sf_lvgl_display_open(&output, &single, &ui) == SF_ERR_INVALID_ARG);
    output.transfer.align_y = 2;
    sink.fail = false;
    sink.count = 0;
    assert(sf_lvgl_display_open(&output, &single, &ui) == SF_OK);
    paint(&ui, 0xff0000);
    assert(!sink.done && sink.count == WIDTH * HEIGHT && frames[0][0][0] == RED);
    sink.count = 0;
    lv_obj_invalidate_area(lv_display_get_screen_active(ui.display), &last);
    lv_refr_now(ui.display);
    assert(sink.count == 8);
    sf_lvgl_display_close(&ui);

    output.wait = drain_strip;
    sink.early = false;
    assert(sf_lvgl_display_open(&output, &single, &ui) == SF_OK);
    paint(&ui, 0x0000ff);
    assert(sink.done);
    lv_display_delete(ui.display);
    assert(!ui.display && !sink.done);
}

static sf_err_t present(void *context, void *pixels, sf_display_done_t done, void *user)
{
    sink_t *sink = context;
    assert(!sink->done && pixels == frames[sink->front ^ 1]);
    ++sink->attempts;
    if (sink->reject) {
        return SF_ERR_BUSY;
    }
    sink->done = done;
    sink->user = user;
    return SF_OK;
}

static sf_err_t drain_frame(void *context)
{
    sink_t *sink = context;
    assert(sink->done);
    if (!sink->fail) {
        sink->front ^= 1;
    }
    finish(sink);
    return SF_OK;
}

static sf_display_t scanout(sink_t *sink)
{
    return (sf_display_t){
        .width = WIDTH,
        .height = HEIGHT,
        .format = SF_PIXEL_RGB565,
        .mode = SF_DISPLAY_FRAMEBUFFER,
        .context = sink,
        .wait = drain_frame,
        .framebuffer =
            {
                .pixels = frames[0],
                .pixels2 = frames[1],
                .stride = sizeof(frames[0][0]),
                .present = present,
            },
    };
}

static void test_scanout(void)
{
    sink_t sink = {0};
    sf_display_t output = scanout(&sink);
    sf_lvgl_display_t ui = {0};
    memset(frames, 0, sizeof(frames));
    assert(sf_lvgl_display_open(&output, NULL, &ui) == SF_OK);
    paint(&ui, 0x00ff00);
    assert(sink.done && !sink.front && frames[0][0][0] == 0 && frames[1][0][0] == GREEN);
    /* Two separate invalidations share one present. LVGL first drains the
     * previous flip and copies unchanged pixels to the new back buffer. */
    lv_obj_t *screen = lv_display_get_screen_active(ui.display);
    lv_area_t a = {1, 2, 4, 6}, b = {48, 23, 50, 25};
    lv_obj_invalidate_area(screen, &a);
    lv_obj_invalidate_area(screen, &b);
    lv_refr_now(ui.display);
    assert(sink.attempts == 2 && sink.completed == 1 && sink.front == 1);
    assert(frames[0][HEIGHT - 1][WIDTH - 1] == GREEN && frames[0][0][WIDTH] == 0);
    assert(sf_lvgl_display_wait(&ui) == SF_OK && sink.front == 0);

    /* A failed flip must never expose the live front as a draw buffer,
     * even with more invalidations before the application notices. */
    for (int rejected = 0; rejected < 2; ++rejected) {
        sink.reject = rejected;
        sink.fail = !rejected;
        unsigned front = sink.front;
        uint16_t original = frames[front][0][0];
        paint(&ui, 0xff0000);
        paint(&ui, 0x0000ff);
        assert(sf_lvgl_display_wait(&ui) == (rejected ? SF_ERR_BUSY : SF_ERR_TIMEOUT));
        assert(frames[front][0][0] == original && frames[front ^ 1][0][0] == BLUE);
        sink.reject = sink.fail = false;
        assert(sf_lvgl_display_retry(&ui) == SF_OK);
        lv_refr_now(ui.display);
        assert(sf_lvgl_display_wait(&ui) == SF_OK && sink.front != front);
        assert(frames[sink.front][0][0] == BLUE);
        paint(&ui, 0x00ff00);
        assert(sf_lvgl_display_wait(&ui) == SF_OK);
    }
    paint(&ui, 0xff0000);
    assert(sink.done);
    sf_lvgl_display_close(&ui);
    assert(!sink.done && frames[sink.front][0][0] == RED);

    output.framebuffer.present = NULL;
    output.framebuffer.pixels2 = NULL;
    output.wait = NULL;
    assert(sf_lvgl_display_open(&output, NULL, &ui) == SF_OK);
    paint(&ui, 0xff0000);
    assert(frames[0][0][0] == RED && frames[0][HEIGHT - 1][WIDTH - 1] == RED);
    sf_lvgl_display_close(&ui);
}

static void test_independent_displays(void)
{
    /* Two simultaneous outputs, including byte padding between RGB888 rows. */
    static _Alignas(4) uint8_t rgb[12][56];
    static uint32_t argb[12][18];
    memset(rgb, 0xa5, sizeof(rgb));
    sf_display_t output = {
        .width = 18,
        .height = 12,
        .format = SF_PIXEL_RGB888,
        .mode = SF_DISPLAY_FRAMEBUFFER,
        .framebuffer = {.pixels = rgb, .stride = sizeof(rgb[0])},
    };
    sf_lvgl_display_t one = {0}, two = {0};
    assert(sf_lvgl_display_open(&output, NULL, &one) == SF_OK);
    output.format = SF_PIXEL_ARGB8888;
    output.framebuffer.pixels = argb;
    output.framebuffer.stride = sizeof(argb[0]);
    assert(sf_lvgl_display_open(&output, NULL, &two) == SF_OK);
    paint(&two, 0xff0000);
    paint(&one, 0x00ff00);
    for (int i = 0; i < 12; ++i) {
        assert(rgb[i][51] == 0 && rgb[i][52] == 0xff && rgb[i][53] == 0);
        assert(rgb[i][54] == 0xa5 && rgb[i][55] == 0xa5);
        assert(argb[i][17] == 0xffff0000);
    }
    sf_lvgl_display_close(&one);
    paint(&two, 0x0000ff);
    assert(argb[0][0] == 0xff0000ff);
    sf_lvgl_display_close(&two);
}

static void test_config(void)
{
    sf_lvgl_display_t ui = {0};
    sf_display_t output = transfer(NULL);
    sf_lvgl_config_t bad = config;
    assert(sf_lvgl_display_open(&output, NULL, &ui) == SF_ERR_INVALID_ARG);
    bad.buffer = &strips[0][1];
    assert(sf_lvgl_display_open(&output, &bad, &ui) == SF_ERR_INVALID_ARG);
    bad = config;
    bad.buffer2 = &strips[0][2];
    assert(sf_lvgl_display_open(&output, &bad, &ui) == SF_ERR_INVALID_ARG);
    bad = config;
    bad.buffer_size = WIDTH * 4 - 1;
    assert(sf_lvgl_display_open(&output, &bad, &ui) == SF_ERR_INVALID_ARG);
    --output.width;
    assert(sf_lvgl_display_open(&output, &config, &ui) == SF_ERR_INVALID_ARG);
    output.format = (sf_pixel_format_t)99;
    assert(sf_lvgl_display_open(&output, &config, &ui) == SF_ERR_NOT_SUPPORTED);
    output = scanout(NULL);
    assert(sf_lvgl_display_open(&output, &config, &ui) == SF_ERR_INVALID_ARG);
    output.framebuffer.pixels2 = frames[0];
    assert(sf_lvgl_display_open(&output, NULL, &ui) == SF_ERR_INVALID_ARG);
    output.framebuffer.pixels2 = NULL;
    assert(sf_lvgl_display_open(&output, NULL, &ui) == SF_ERR_INVALID_ARG);
    output.framebuffer.present = NULL;
    output.framebuffer.stride = WIDTH * 2 - 1;
    assert(sf_lvgl_display_open(&output, NULL, &ui) == SF_ERR_INVALID_ARG);
    output.framebuffer.stride = SIZE_MAX;
    assert(sf_lvgl_display_open(&output, NULL, &ui) == SF_ERR_INVALID_ARG);
}

int main(void)
{
    sf_lvgl_display_t ui = {0};
    sf_display_t output = transfer(NULL);
    assert(sf_lvgl_display_open(&output, &config, &ui) == SF_ERR_INVALID_STATE);
    lv_init();
    test_config();
    test_transfer();
    test_scanout();
    test_independent_displays();
    assert(lv_mem_test() == LV_RESULT_OK);
    lv_deinit();
    return 0;
}
