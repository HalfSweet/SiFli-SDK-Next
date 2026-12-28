#include "components/co5300/co5300.h"
#include "components/runtime/time.h"
#include <assert.h>
#include <stdbool.h>
#include <string.h>

struct sf_lcdc {
    int unused;
};
static struct sf_lcdc lcd;
static _Alignas(4) uint16_t pixels[8];
static bool present;
static unsigned writes, blits, elapsed, fail_at;
static uint8_t regs[256][4], last;
static sf_lcdc_done_t completion;
static void *callback_user;
static sf_err_t result;
static unsigned completed;

void sf_sleep_ms(uint32_t ms)
{
    elapsed += ms;
}

sf_err_t sf_lcdc_read(sf_lcdc_handle_t bus, uint32_t cmd, uint8_t *data, size_t n)
{
    assert(bus == &lcd && cmd == 0x03000400 && n == 3);
    memcpy(data, present ? "\x33\x11\0" : "\xff\xff\xff", 3);
    return SF_OK;
}

sf_err_t sf_lcdc_write(sf_lcdc_handle_t bus, uint32_t cmd, const uint8_t *data, size_t n)
{
    assert(bus == &lcd && (cmd & 0xffff00ff) == 0x02000000 && n <= 4);
    if (completion)
        return SF_ERR_BUSY;
    if (++writes == fail_at)
        return SF_ERR_TIMEOUT;
    last = cmd >> 8;
    if (n)
        memcpy(regs[last], data, n);
    return SF_OK;
}

sf_err_t sf_lcdc_write_rgb565(sf_lcdc_handle_t bus, uint32_t cmd, const uint16_t *data, uint16_t w,
                              uint16_t h)
{
    assert(bus == &lcd && cmd == 0x32002c00 && data == pixels && w == 4 && h == 2);
    assert(!memcmp(regs[0x2a], "\x01\x82\x01\x85", 4));
    assert(!memcmp(regs[0x2b], "\x01\xc0\x01\xc1", 4));
    ++blits;
    return SF_OK;
}

sf_err_t sf_lcdc_write_rgb565_async(sf_lcdc_handle_t bus, uint32_t cmd, const uint16_t *data,
                                    uint16_t w, uint16_t h, sf_lcdc_done_t done, void *user)
{
    assert(!completion && done);
    assert(sf_lcdc_write_rgb565(bus, cmd, data, w, h) == SF_OK);
    completion = done;
    callback_user = user;
    return SF_OK;
}

sf_err_t sf_lcdc_wait(sf_lcdc_handle_t bus)
{
    assert(bus == &lcd);
    if (!completion)
        return SF_OK;
    sf_lcdc_done_t done = completion;
    completion = NULL;
    done(callback_user, result);
    return result;
}

static void finished(void *user, sf_err_t err)
{
    assert(user == &completed && err == result);
    ++completed;
}

static void check_output(sf_co5300_handle_t panel)
{
    assert(!sf_co5300_display(NULL).width);
    sf_display_t out = sf_co5300_display(panel);
    assert(out.mode == SF_DISPLAY_TRANSFER && out.format == SF_PIXEL_RGB565);
    assert(out.width == 390 && out.height == 450 && out.context == panel);
    assert(out.transfer.align_x == 2 && out.transfer.align_y == 2);
    sf_rect_t area = {386, 448, 4, 2};
    unsigned before = writes;
    assert(out.transfer.submit(panel, NULL, pixels, finished, &completed) == SF_ERR_INVALID_ARG);
    assert(out.transfer.submit(panel, &area, pixels, NULL, &completed) == SF_ERR_INVALID_ARG);
    assert(out.transfer.submit(panel, &area, pixels + 1, finished, &completed) ==
           SF_ERR_INVALID_ARG);
    area.y = 447;
    assert(out.transfer.submit(panel, &area, pixels, finished, &completed) == SF_ERR_INVALID_ARG);
    assert(writes == before);
    area.y = 448;
    fail_at = writes + 2;
    assert(out.transfer.submit(panel, &area, pixels, finished, &completed) == SF_ERR_TIMEOUT);
    assert(out.wait(panel) == SF_OK && !completed);
    assert(out.transfer.submit(panel, &area, pixels, finished, &completed) == SF_OK);
    assert(!completed && blits == 2);
    before = writes;
    assert(out.transfer.submit(panel, &area, pixels, finished, &completed) == SF_ERR_BUSY);
    assert(sf_co5300_write(panel, 386, 448, 4, 2, pixels) == SF_ERR_BUSY);
    assert(sf_co5300_set_brightness(panel, 80) == SF_ERR_BUSY);
    assert(sf_co5300_close(panel) == SF_ERR_BUSY && writes == before);
    result = SF_ERR_IO;
    assert(out.wait(panel) == SF_ERR_IO && completed == 1);
    assert(out.wait(panel) == SF_OK && completed == 1);
    assert(sf_co5300_set_brightness(panel, 80) == SF_OK);
    result = SF_OK;
    assert(out.transfer.submit(panel, &area, pixels, finished, &completed) == SF_OK);
    assert(out.wait(panel) == SF_OK && completed == 2 && blits == 3);
}

int main(void)
{
    sf_co5300_handle_t panel = NULL;
    assert(sf_co5300_open(&lcd, &sf_co5300_sflcm1p85, &panel) == SF_ERR_NOT_SUPPORTED && !panel &&
           !writes);
    present = true;
    fail_at = 3;
    assert(sf_co5300_open(&lcd, &sf_co5300_sflcm1p85, &panel) == SF_ERR_TIMEOUT && !panel);
    assert(sf_co5300_open(&lcd, &sf_co5300_sflcm1p85, &panel) == SF_OK);
    assert(last == 0x29 && elapsed >= 190 && regs[0x3a][0] == 0x55 && regs[0xc4][0] == 0x80);
    assert(!memcmp(regs[0x2a], "\0\0\x01\x85", 4));
    assert(!memcmp(regs[0x2b], "\0\0\x01\xc1", 4));
    assert(sf_co5300_open(&lcd, &sf_co5300_sflcm1p85, &panel) == SF_ERR_BUSY);
    assert(sf_co5300_set_brightness(panel, 101) == SF_ERR_INVALID_ARG);
    assert(sf_co5300_set_brightness(panel, 50) == SF_OK && regs[0x51][0] == 128);
    unsigned before = writes;
    assert(sf_co5300_write(panel, 388, 448, 4, 2, pixels) == SF_ERR_INVALID_ARG);
    assert(sf_co5300_write(panel, 0, 0, 2, 2, pixels + 1) == SF_ERR_INVALID_ARG);
    assert(sf_co5300_write(panel, 0, 0, 3, 2, pixels) == SF_ERR_INVALID_ARG);
    assert(sf_co5300_write(panel, 0, UINT16_MAX - 1, 2, 2, pixels) == SF_ERR_INVALID_ARG);
    assert(writes == before);
    fail_at = writes + 2;
    assert(sf_co5300_write(panel, 386, 448, 4, 2, pixels) == SF_ERR_TIMEOUT && blits == 0);
    assert(sf_co5300_write(panel, 386, 448, 4, 2, pixels) == SF_OK && blits == 1);
    check_output(panel);
    fail_at = writes + 1;
    assert(sf_co5300_close(panel) == SF_ERR_TIMEOUT);
    assert(!sf_co5300_display(panel).width);
    assert(sf_co5300_set_brightness(panel, 25) == SF_ERR_INVALID_STATE);
    assert(sf_co5300_close(panel) == SF_OK && last == 0x10);
    assert(!sf_co5300_display(panel).width);
    assert(sf_co5300_close(panel) == SF_ERR_INVALID_STATE);

    present = false; /* This module has no readable ID. */
    elapsed = 0;
    assert(sf_co5300_open(&lcd, NULL, &panel) == SF_ERR_INVALID_ARG);
    assert(sf_co5300_open(&lcd, &sf_co5300_h0214f002, &panel) == SF_OK && elapsed >= 670);
    assert(!memcmp(regs[0x2a], "\0\0\x01\xdf", 4) && !memcmp(regs[0x2b], "\0\0\x01\xdf", 4));
    assert(regs[0x36][0] == 0xc0 && sf_co5300_display(panel).width == 480);
    assert(sf_co5300_write(panel, 478, 0, 4, 2, pixels) == SF_ERR_INVALID_ARG);
    return 0;
}
