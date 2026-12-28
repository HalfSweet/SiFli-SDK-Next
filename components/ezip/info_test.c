#undef NDEBUG
#include "components/ezip/ezip.h"
#include "test_turn.ezip.h"
#include "testing/blink.ezip.h"
#include "testing/disc.ezip.h"
#include "testing/dots.ezip.h"
#include <assert.h>
#include <string.h>

static void test_images(void)
{
    sf_ezip_info_t info;
    assert(sf_ezip_get_info(ezip_disc, &info) == SF_OK);
    assert(info.stream_size == sizeof(ezip_disc) && info.width == 24 && info.height == 24);
    assert(info.format == SF_EZIP_ARGB8565 && info.pixel_size == 3);
    assert(info.window == 2048 && info.block_rows == 8);

    /* Four colors take a palette, which decodes to ARGB8888. */
    assert(sf_ezip_get_info(ezip_dots, &info) == SF_OK);
    assert((ezip_dots[4] & 15) == 3 && ezip_dots[5] == 2);
    assert(info.stream_size == sizeof(ezip_dots) && info.width == 30 && info.height == 20);
    assert(info.format == SF_EZIP_ARGB8888 && info.pixel_size == 4 && info.block_rows == 0);
}

static void test_animations(void)
{
    sf_ezip_info_t info;
    assert(sf_ezip_get_info(ezip_blink, &info) == SF_OK);
    assert(info.stream_size == sizeof(ezip_blink) && info.width == 20 && info.height == 12);
    assert(info.format == SF_EZIP_RGB565 && info.frames == 3 && info.plays == 2);
    /* The first frame draws the picture. The next ones move a rectangle of 4x5 by 6 pixels. */
    static const sf_ezip_frame_t expected[] = {
        {.area = {0, 0, 20, 12}, .delay_ms = 50},
        {.area = {2, 4, 10, 5}, .delay_ms = 60},
        {.area = {8, 4, 10, 5}, .delay_ms = 70},
    };
    sf_ezip_frame_t frame;
    for (uint32_t n = 0; n < 3; ++n) {
        assert(sf_ezip_get_frame(ezip_blink, n, &frame) == SF_OK);
        assert(memcmp(&frame.area, &expected[n].area, sizeof(frame.area)) == 0);
        assert(frame.delay_ms == expected[n].delay_ms);
        assert(frame.dispose == SF_EZIP_KEEP && !frame.blend);
    }
    assert(sf_ezip_get_frame(ezip_blink, 3, &frame) == SF_ERR_INVALID_ARG);
    assert(sf_ezip_get_frame(ezip_blink, 0, NULL) == SF_ERR_INVALID_ARG);
    assert(sf_ezip_get_frame(ezip_dots, 0, &frame) == SF_ERR_INVALID_ARG);

    /* A palette moves the table of the frames. */
    assert(sf_ezip_get_info(ezip_test_turn, &info) == SF_OK);
    assert((ezip_test_turn[4] & 15) == 3 && info.format == SF_EZIP_ARGB8888);
    assert(info.frames == 2 && info.plays == 3);
    assert(sf_ezip_get_frame(ezip_test_turn, 1, &frame) == SF_OK && frame.delay_ms == 40);
}

/* The decoder follows the table and the headers of the frames to any address. */
static void test_damaged_frames(void)
{
    enum { TABLE = 24, FIRST = 36 };
    static const struct {
        size_t at;
        uint8_t value;
    } damage[] = {
        {TABLE + 0, 1},   /* Behind the stream. */
        {TABLE + 3, 38},  /* Not a multiple of 4. */
        {TABLE + 3, 32},  /* Within the table. */
        {FIRST + 3, 1},   /* Number of another frame. */
        {FIRST + 7, 0},   /* No width. */
        {FIRST + 11, 13}, /* Higher than the picture. */
        {FIRST + 15, 1},  /* Beyond the right edge. */
        {FIRST + 24, 3},  /* Unknown use of the area. */
        {FIRST + 26, 1},  /* More data than the stream holds. */
    };
    static _Alignas(4) uint8_t copy[sizeof(ezip_blink)];
    sf_ezip_frame_t frame;
    for (size_t n = 0; n < sizeof(damage) / sizeof(damage[0]); ++n) {
        memcpy(copy, ezip_blink, sizeof(copy));
        assert(sf_ezip_get_frame(copy, 0, &frame) == SF_OK);
        copy[damage[n].at] = damage[n].value;
        assert(sf_ezip_get_frame(copy, 0, &frame) == SF_ERR_INVALID_ARG);
        assert(sf_ezip_get_frame(copy, 1, &frame) == SF_OK);
    }
}

static void test_output_size(void)
{
    sf_ezip_info_t info = {.pixel_size = 3};
    assert(sf_ezip_output_size(&info, &(sf_ezip_area_t){.width = 5, .height = 3}) == 48);
    assert(sf_ezip_output_size(&info, &(sf_ezip_area_t){.width = 4, .height = 2}) == 24);
    assert(sf_ezip_output_size(&info, &(sf_ezip_area_t){.width = 65535, .height = 65535}) ==
           (3ull * 65535 * 65535 + 3) / 4 * 4);
}

static void reject(size_t at, uint8_t value)
{
    static _Alignas(4) uint8_t copy[sizeof(ezip_disc)];
    memcpy(copy, ezip_disc, sizeof(copy));
    copy[at] = value;
    sf_ezip_info_t info;
    memset(&info, 0xa5, sizeof(info));
    sf_ezip_info_t before = info;
    assert(sf_ezip_get_info(copy, &info) == SF_ERR_INVALID_ARG);
    assert(memcmp(&info, &before, sizeof(info)) == 0);
}

static void test_other_data(void)
{
    sf_ezip_info_t info;
    assert(sf_ezip_get_info(NULL, &info) == SF_ERR_INVALID_ARG);
    assert(sf_ezip_get_info(ezip_disc + 1, &info) == SF_ERR_INVALID_ARG);
    assert(sf_ezip_get_info(ezip_disc, NULL) == SF_ERR_INVALID_ARG);
    reject(4, 0x0c); /* No mode. */
    reject(4, 0x4d); /* No format. */
    reject(4, 0x43); /* A palette with 24 bits. */
    reject(5, 16);   /* ARGB8565 with 16 bits. */
    reject(9, 0);    /* No width. */
    reject(11, 0);   /* No height. */
    reject(17, 0);   /* No rows in a block. */
    reject(17, 12);  /* Not a power of two. */
}

int main(void)
{
    test_images();
    test_animations();
    test_damaged_frames();
    test_output_size();
    test_other_data();
    return 0;
}
