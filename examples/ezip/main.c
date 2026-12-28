#include "badge.ezip.h"
#include "components/clock/clock.h"
#include "components/cmsis/cm33.h"
#include "components/ezip/ezip.h"
#include "components/log/log.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include "dial.ezip.h"
#include "spinner.ezip.h"
#include <stdatomic.h>
#include <string.h>

#define CHECK(expression)                                                                          \
    do {                                                                                           \
        if (!(expression)) {                                                                       \
            SF_LOGE("ezip", "line %d: %s", __LINE__, #expression);                                 \
            return false;                                                                          \
        }                                                                                          \
    } while (0)

static uint32_t badge[64 * 64];

static unsigned microseconds(uint32_t start)
{
    return (unsigned)((DWT->CYCCNT - start) / (sf_clock_get_hz(SF_CLOCK_HCLK) / 1000000u));
}

/* Blue, green, red and alpha of a pixel. */
static bool similar(uint32_t pixel, uint32_t expected)
{
    for (unsigned shift = 0; shift < 32; shift += 8) {
        int difference = (int)(pixel >> shift & 0xff) - (int)(expected >> shift & 0xff);
        if (difference < -8 || difference > 8) {
            return false;
        }
    }
    return true;
}

/* An image with alpha to SRAM. */
static bool decode_badge(sf_ezip_handle_t ezip)
{
    sf_ezip_info_t info;
    CHECK(sf_ezip_get_info(ezip_badge, &info) == SF_OK);
    CHECK(info.format == SF_EZIP_ARGB8888 && info.width == 64 && info.height == 64);
    uint32_t start = DWT->CYCCNT;
    CHECK(sf_ezip_decode(ezip, ezip_badge, NULL, badge, sizeof(badge)) == SF_OK);
    SF_LOGI("ezip", "badge %ux%u: %u to %u bytes in %u us", info.width, info.height,
            (unsigned)info.stream_size, (unsigned)sizeof(badge), microseconds(start));
    CHECK(badge[0] == 0 && similar(badge[8 * 64 + 32], 0xffde3b46u) &&
          similar(badge[41 * 64 + 27], 0xffffffffu));
    return true;
}

/* A whole screen, then an area of it on its own. */
static bool decode_dial(sf_ezip_handle_t ezip)
{
    static const sf_ezip_area_t area = {.x = 61, .y = 150, .width = 75, .height = 40};
    static _Alignas(4) uint16_t screen[240 * 240], piece[75 * 40];
    sf_ezip_info_t info;
    CHECK(sf_ezip_get_info(ezip_dial, &info) == SF_OK);
    CHECK(info.format == SF_EZIP_RGB565 && info.width == 240 && info.height == 240);
    uint32_t start = DWT->CYCCNT;
    CHECK(sf_ezip_decode(ezip, ezip_dial, NULL, screen, sizeof(screen)) == SF_OK);
    unsigned screen_time = microseconds(start);
    start = DWT->CYCCNT;
    CHECK(sf_ezip_decode(ezip, ezip_dial, &area, piece, sizeof(piece)) == SF_OK);
    SF_LOGI("ezip", "dial %ux%u: %u to %u bytes in %u us, %ux%u area in %u us", info.width,
            info.height, (unsigned)info.stream_size, (unsigned)sizeof(screen), screen_time,
            area.width, area.height, microseconds(start));
    for (unsigned row = 0; row < area.height; ++row) {
        CHECK(memcmp(&piece[row * area.width], &screen[(area.y + row) * info.width + area.x],
                     area.width * sizeof(*piece)) == 0);
    }
    return true;
}

static void finished(sf_dma_event_t event, void *user)
{
    atomic_store((atomic_int *)user, event == SF_DMA_DONE ? 1 : -1);
}

/* The task goes on while the decoder works. */
static bool decode_in_background(sf_ezip_handle_t ezip)
{
    static uint32_t copy[64 * 64];
    atomic_int state = 0;
    CHECK(sf_ezip_decode_async(ezip, ezip_badge, NULL, copy, sizeof(copy), finished, &state) ==
          SF_OK);
    for (unsigned ms = 0; ms < 100 && !atomic_load(&state); ++ms) {
        sf_sleep_ms(1);
    }
    CHECK(sf_ezip_cancel(ezip) == SF_OK);
    CHECK(atomic_load(&state) == 1 && memcmp(copy, badge, sizeof(copy)) == 0);
    return true;
}

/* Play an animation twice. Each frame overwrites an area of the picture. */
static bool play_spinner(sf_ezip_handle_t ezip)
{
    enum { SIZE = 48 };
    static uint32_t picture[SIZE * SIZE], area[SIZE * SIZE], first[SIZE * SIZE];
    sf_ezip_info_t info;
    CHECK(sf_ezip_get_info(ezip_spinner, &info) == SF_OK);
    CHECK(info.format == SF_EZIP_ARGB8888 && info.width == SIZE && info.height == SIZE);
    unsigned decoding = 0;
    for (uint32_t n = 0; n < 2 * info.frames; ++n) {
        sf_ezip_frame_t frame;
        CHECK(sf_ezip_get_frame(ezip_spinner, n % info.frames, &frame) == SF_OK);
        uint32_t start = DWT->CYCCNT;
        CHECK(sf_ezip_decode_frame(ezip, ezip_spinner, n % info.frames, area, sizeof(area)) ==
              SF_OK);
        decoding += microseconds(start);
        for (unsigned row = 0; row < frame.area.height; ++row) {
            memcpy(&picture[(frame.area.y + row) * SIZE + frame.area.x],
                   &area[row * frame.area.width], frame.area.width * sizeof(*area));
        }
        if (n == 0) {
            memcpy(first, picture, sizeof(first));
        }
        CHECK((memcmp(first, picture, sizeof(first)) == 0) == (n % info.frames == 0));
        sf_sleep_ms(frame.delay_ms);
    }
    SF_LOGI("ezip", "spinner %ux%u: %u frames in %u bytes, %u us for each", info.width, info.height,
            (unsigned)info.frames, (unsigned)info.stream_size,
            decoding / (2 * (unsigned)info.frames));
    return true;
}

/* The decoder reports damaged streams and works again after them. */
static bool reject_damage(sf_ezip_handle_t ezip)
{
    static _Alignas(4) uint8_t damaged[sizeof(ezip_badge)];
    memcpy(damaged, ezip_badge, sizeof(damaged));
    damaged[4] = 0;
    CHECK(sf_ezip_decode(ezip, damaged, NULL, badge, sizeof(badge)) == SF_ERR_INVALID_ARG);
    CHECK(sf_ezip_decode(ezip, ezip_badge, NULL, badge, sizeof(badge) - 4) == SF_ERR_INVALID_ARG);
    return decode_badge(ezip);
}

int sf_app_main(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    sf_ezip_handle_t ezip;
    if (sf_ezip_open(&ezip) != SF_OK) {
        SF_LOGE("ezip", "open failed");
        return 1;
    }
    bool ok = decode_badge(ezip) && decode_dial(ezip) && decode_in_background(ezip) &&
              play_spinner(ezip) && reject_damage(ezip);
    if (sf_ezip_close(ezip) != SF_OK || !ok) {
        return 1;
    }
    SF_LOGI("ezip", "PASS");
    return 0;
}
