#include "components/btim/btim.h"
#include "components/cmsis/cm33.h"
#include "components/lptim/lptim.h"
#include "components/rtc/rtc.h"
#include "components/runtime/api.h"
#include <stddef.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr))                                                                               \
            return __LINE__;                                                                       \
    } while (0)

static sf_btim_handle_t last;

static void tick(sf_btim_handle_t timer, void *user)
{
    last = timer;
    ++*(unsigned *)user;
}

static int check_btim(void)
{
    sf_btim_handle_t a, b, other = NULL;
    unsigned calls = 0;
    sf_btim_config_t config = {.tick_hz = 1000000};
    CHECK(sf_btim_open(&sf_btim1, &config, &other) == SF_ERR_INVALID_ARG && !other);
    config.period_ticks = 1;
    CHECK(sf_btim_open(&sf_btim1, &config, &other) == SF_ERR_INVALID_ARG && !other);
    config.period_ticks = (1ULL << 32) + 1;
    CHECK(sf_btim_open(&sf_btim1, &config, &other) == SF_ERR_INVALID_ARG);
    config.period_ticks--;
    config.tick_hz = 1234567;
    CHECK(sf_btim_open(&sf_btim1, &config, &other) == SF_ERR_NOT_SUPPORTED);
    config.tick_hz = 1000000;
    CHECK(sf_btim_open(&sf_btim1, &config, &a) == SF_OK);
    CHECK(sf_btim_open(&sf_btim1, &config, &other) == SF_ERR_BUSY && !other);
    config.period_ticks = 100000;
    config.one_shot = true;
    config.on_update = tick;
    config.user = &calls;
    CHECK(sf_btim_open(&sf_btim2, &config, &b) == SF_OK);
    CHECK(sf_btim_start(a) == SF_OK && sf_btim_start(a) == SF_ERR_BUSY);
    uint32_t ticks = 0;
    CHECK(sf_btim_count(a, &ticks) == SF_OK && ticks == 0xfedcba98);
    bool elapsed = false;
    CHECK(sf_btim_elapsed(a, &elapsed) == SF_OK && elapsed);
    CHECK(sf_btim_elapsed(a, &elapsed) == SF_OK && !elapsed);
    CHECK(sf_btim_elapsed(b, &elapsed) == SF_ERR_INVALID_STATE);
    for (unsigned i = 1; i <= 2; ++i) {
        CHECK(sf_btim_start(b) == SF_OK);
        CHECK(sf_btim_start(b) == SF_ERR_BUSY);
        CHECK(NVIC_GetEnableIRQ(BTIM2_IRQn) && NVIC_GetPriority(BTIM2_IRQn) == 5);
        __VECTOR_TABLE[16 + BTIM2_IRQn]();
        __VECTOR_TABLE[16 + BTIM2_IRQn]();
        CHECK(last == b && calls == i);
    }
    CHECK(sf_btim_start(b) == SF_OK && sf_btim_stop(b) == SF_OK);
    __VECTOR_TABLE[16 + BTIM2_IRQn]();
    CHECK(calls == 2 && !NVIC_GetEnableIRQ(BTIM2_IRQn));
    CHECK(sf_btim_close(b) == SF_OK && sf_btim_count(b, &ticks) == SF_ERR_INVALID_STATE);
    CHECK(sf_btim_close(a) == SF_OK);
    config.on_update = NULL;
    config.period_ticks = 2;
    CHECK(sf_btim_open(&sf_btim2, &config, &b) == SF_OK);
    CHECK(sf_btim_start(b) == SF_OK && sf_btim_start(b) == SF_ERR_BUSY);
    CHECK(sf_btim_elapsed(b, &elapsed) == SF_OK && elapsed);
    CHECK(sf_btim_start(b) == SF_OK && sf_btim_close(b) == SF_OK);
    return 0;
}

static void wake(sf_rtc_handle_t rtc, void *user)
{
    if (rtc) {
        ++*(unsigned *)user;
    }
}

static int check_rtc(void)
{
    sf_rtc_handle_t rtc, other = NULL;
    sf_rtc_config_t config = {.clock_hz = 255};
    CHECK(sf_rtc_open(&sf_rtc, &config, &other) == SF_ERR_INVALID_ARG);
    config.clock_hz = 9800;
    CHECK(sf_rtc_open(&sf_rtc, &config, &rtc) == SF_OK);
    CHECK(sf_rtc_open(&sf_rtc, NULL, &other) == SF_ERR_BUSY && !other);
    sf_rtc_datetime_t now = {.year = 1234};
    /* Exercise a cold calendar, malformed BCD and a midnight collision. */
    CHECK(sf_rtc_read(rtc, &now) == SF_ERR_INVALID_STATE && now.year == 1234);
    CHECK(sf_rtc_read(rtc, &now) == SF_ERR_IO && now.year == 1234);
    CHECK(sf_rtc_read(rtc, &now) == SF_OK && now.year == 2026 && now.month == 12 && now.day == 1 &&
          now.hour == 0 && now.minute == 0 && now.second == 0);

    sf_rtc_datetime_t leap = {2023, 2, 29, 23, 59, 58};
    CHECK(sf_rtc_set(rtc, &leap) == SF_ERR_INVALID_ARG);
    leap.year = 2024;
    CHECK(sf_rtc_set(rtc, &leap) == SF_ERR_TIMEOUT); /* Init request never acknowledged. */
    CHECK(sf_rtc_set(rtc, &leap) == SF_ERR_TIMEOUT); /* Shadow sync stalls. */
    CHECK(sf_rtc_set(rtc, &leap) == SF_OK);
    CHECK(sf_rtc_read(rtc, &now) == SF_OK && now.year == 2024 && now.month == 2 && now.day == 29 &&
          now.hour == 23 && now.minute == 59 && now.second == 58);
    unsigned alarms = 0;
    sf_rtc_alarm_t alarm = {
        .hour = 24, .minute = 47, .second = 39, .on_alarm = wake, .user = &alarms};
    CHECK(sf_rtc_set_alarm(rtc, &alarm) == SF_ERR_INVALID_ARG);
    alarm.hour = 21;
    CHECK(sf_rtc_set_alarm(rtc, &alarm) == SF_OK);
    CHECK(sf_rtc_set_alarm(rtc, &alarm) == SF_ERR_BUSY && sf_rtc_set(rtc, &leap) == SF_ERR_BUSY);
    CHECK(NVIC_GetEnableIRQ(RTC_IRQn) && NVIC_GetPriority(RTC_IRQn) == 5);
    __VECTOR_TABLE[16 + RTC_IRQn]();
    __VECTOR_TABLE[16 + RTC_IRQn]();
    CHECK(alarms == 1);
    CHECK(sf_rtc_close(rtc) == SF_ERR_TIMEOUT);
    CHECK(sf_rtc_open(&sf_rtc, NULL, &other) == SF_ERR_BUSY);
    CHECK(sf_rtc_close(rtc) == SF_OK && !NVIC_GetEnableIRQ(RTC_IRQn));
    CHECK(sf_rtc_read(rtc, &now) == SF_ERR_INVALID_STATE);
    CHECK(sf_rtc_open(&sf_rtc, NULL, &rtc) == SF_OK);
    CHECK(sf_rtc_set(rtc, &leap) == SF_OK);
    CHECK(sf_rtc_set_alarm(rtc, &alarm) == SF_OK);
    CHECK(sf_rtc_cancel_alarm(rtc) == SF_OK);
    __VECTOR_TABLE[16 + RTC_IRQn]();
    CHECK(alarms == 1 && sf_rtc_close(rtc) == SF_OK);
    return 0;
}

static void overflow(sf_lptim_handle_t timer, void *user)
{
    if (timer) {
        ++*(unsigned *)user;
    }
}

static int check_lptim(void)
{
    sf_lptim_handle_t a, b, other = NULL;
    unsigned calls = 0;
    sf_lptim_config_t config = {.clock = SF_LPTIM_LPCLK, .divider = 3, .reload = 0xffffff};
    CHECK(sf_lptim_open(&sf_lptim1, &config, &other) == SF_ERR_INVALID_ARG);
    config.divider = 128;
    CHECK(sf_lptim_open(&sf_lptim1, &config, &other) == SF_ERR_BUSY && !other);
    CHECK(sf_lptim_open(&sf_lptim1, &config, &a) == SF_OK);
    CHECK(sf_lptim_open(&sf_lptim1, &config, &other) == SF_ERR_BUSY && !other);
    CHECK(sf_lptim_start(a) == SF_ERR_TIMEOUT);
    CHECK(sf_lptim_close(a) == SF_ERR_TIMEOUT);
    CHECK(sf_lptim_start(a) == SF_OK && sf_lptim_start(a) == SF_ERR_BUSY);
    uint32_t count = 12;
    CHECK(sf_lptim_count(a, &count) == SF_ERR_TIMEOUT && count == 12);
    CHECK(sf_lptim_count(a, &count) == SF_OK && count == 0xabc123);
    bool elapsed = false;
    CHECK(sf_lptim_elapsed(a, &elapsed) == SF_OK && elapsed);
    CHECK(sf_lptim_elapsed(a, &elapsed) == SF_OK && !elapsed);
    config.clock = SF_LPTIM_PCLK2;
    config.divider = 2;
    config.reload = 0x1000000;
    CHECK(sf_lptim_open(&sf_lptim2, &config, &other) == SF_ERR_INVALID_ARG);
    config.reload = 128;
    config.one_shot = true;
    config.on_overflow = overflow;
    config.user = &calls;
    CHECK(sf_lptim_open(&sf_lptim2, &config, &b) == SF_OK);
    CHECK(sf_lptim_elapsed(b, &elapsed) == SF_ERR_INVALID_STATE);
    for (unsigned i = 1; i <= 2; ++i) {
        CHECK(sf_lptim_start(b) == SF_OK && sf_lptim_start(b) == SF_ERR_BUSY);
        CHECK(NVIC_GetEnableIRQ(LPTIM2_IRQn) && NVIC_GetPriority(LPTIM2_IRQn) == 5);
        __VECTOR_TABLE[16 + LPTIM2_IRQn]();
        __VECTOR_TABLE[16 + LPTIM2_IRQn]();
        CHECK(calls == i && !NVIC_GetEnableIRQ(LPTIM2_IRQn));
    }
    CHECK(sf_lptim_start(b) == SF_OK && sf_lptim_stop(b) == SF_OK);
    __VECTOR_TABLE[16 + LPTIM2_IRQn]();
    CHECK(calls == 2);
    CHECK(sf_lptim_close(a) == SF_OK && sf_lptim_count(a, &count) == SF_ERR_INVALID_STATE);
    CHECK(sf_lptim_close(b) == SF_OK);
    return 0;
}

int sf_app_main(void)
{
    int err = check_btim();
    if (!err) {
        err = check_rtc();
    }
    return err ? err : check_lptim();
}
