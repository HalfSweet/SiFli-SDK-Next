/* MMIO fixtures exercise the same application on both HCPU platforms. */
#include "components/cmsis/cm33.h"
#include "components/gpio/gpio.h"
#include "components/crc/crc.h"
#include "components/efuse/efuse.h"
#include "components/rng/rng.h"
#include "components/runtime/api.h"
#include "components/timer/pwm.h"
#include "components/wdt/wdt.h"
#ifdef SF32LB52X
#include "components/extdma/extdma.h"
#endif

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr))                                                                               \
            return __LINE__;                                                                       \
    } while (0)

static void dispatch(IRQn_Type irq)
{
    void (*handler)(void) = (void (*)(void))NVIC_GetVector(irq);
    handler();
}

static void edge(sf_gpio_line_t line, void *user)
{
    *(unsigned *)user += line.index;
}

static void update(sf_timer_handle_t timer, void *user)
{
    (void)timer;
    ++*(unsigned *)user;
}

static int check_timers(void)
{
    unsigned ticks = 0;
    sf_timer_handle_t first, second, other = NULL;
    sf_timer_config_t config = {.tick_hz = 1234567, .period_ticks = 1000};
    CHECK(sf_timer_open(&sf_gptim1, &config, &other) == SF_ERR_NOT_SUPPORTED && !other);
    config.tick_hz = 1000000;
    CHECK(sf_timer_open(&sf_gptim1, &config, &first) == SF_OK);
    CHECK(sf_timer_open(&sf_gptim1, &config, &other) == SF_ERR_BUSY && !other);
    config.one_shot = true;
    config.on_update = update;
    config.user = &ticks;
    CHECK(sf_timer_open(&sf_gptim2, &config, &second) == SF_OK);
    CHECK(sf_pwm_set(second, 1, 1) == SF_ERR_NOT_SUPPORTED);
    CHECK(sf_pwm_set(first, 0, 100) == SF_ERR_INVALID_ARG);
    CHECK(sf_pwm_set(first, 1, 1001) == SF_ERR_INVALID_ARG);
    CHECK(sf_pwm_set(first, 1, 250) == SF_OK && sf_pwm_set(first, 4, 1000) == SF_OK);
    CHECK(sf_timer_start(first) == SF_OK && sf_timer_start(first) == SF_ERR_BUSY);
    CHECK(sf_pwm_set(first, 2, 100) == SF_ERR_BUSY);
    CHECK(sf_pwm_set(first, 1, 750) == SF_OK && sf_pwm_set(first, 4, 0) == SF_OK);
    CHECK(sf_pwm_disable(first, 4) == SF_OK);
    uint16_t count = 0;
    CHECK(sf_timer_count(first, &count) == SF_OK && count == 123);
    CHECK(sf_timer_start(second) == SF_OK);
    CHECK(NVIC_GetEnableIRQ(GPTIM2_IRQn) && NVIC_GetPriority(GPTIM2_IRQn) == 5);
    CHECK(sf_timer_start(second) == SF_ERR_BUSY);
    dispatch(GPTIM2_IRQn);
    dispatch(GPTIM2_IRQn);
    CHECK(ticks == 1);
    CHECK(sf_timer_start(second) == SF_OK);
    CHECK(NVIC_GetEnableIRQ(GPTIM2_IRQn) && NVIC_GetPriority(GPTIM2_IRQn) == 5);
    CHECK(sf_timer_start(second) == SF_ERR_BUSY);
    dispatch(GPTIM2_IRQn);
    CHECK(ticks == 2);
    CHECK(sf_timer_close(second) == SF_OK);
    CHECK(!NVIC_GetEnableIRQ(GPTIM2_IRQn));
    CHECK(sf_timer_start(second) == SF_ERR_INVALID_STATE);
    CHECK(sf_timer_stop(first) == SF_OK && sf_timer_start(first) == SF_OK);
    CHECK(sf_timer_close(first) == SF_OK);
    return 0;
}

static int check_watchdog(void)
{
    sf_wdt_config_t config = {.timeout_ticks = 0x1000000};
    sf_wdt_handle_t watchdog, other = NULL;
    CHECK(sf_wdt_open(&sf_wdt_hcpu, &config, &other) == SF_ERR_INVALID_ARG && !other);
    config.timeout_ticks = 32768;
    /* The model starts with a running watchdog that is write-protected at first. */
    CHECK(sf_wdt_open(&sf_wdt_hcpu, &config, &other) == SF_ERR_BUSY && !other);
    CHECK(sf_wdt_open(&sf_wdt_hcpu, &config, &watchdog) == SF_OK);
    CHECK(sf_wdt_open(&sf_wdt_hcpu, &config, &other) == SF_ERR_BUSY && !other);
    CHECK(sf_wdt_feed(watchdog) == SF_ERR_INVALID_STATE);
    CHECK(sf_wdt_start(watchdog) == SF_OK && sf_wdt_start(watchdog) == SF_ERR_BUSY);
    CHECK(sf_wdt_feed(watchdog) == SF_OK);
    CHECK(sf_wdt_close(watchdog) == SF_ERR_TIMEOUT);
    CHECK(sf_wdt_open(&sf_wdt_hcpu, &config, &other) == SF_ERR_BUSY && !other);
    CHECK(sf_wdt_close(watchdog) == SF_OK && sf_wdt_feed(watchdog) == SF_ERR_INVALID_STATE);
    return 0;
}

#ifdef SF32LB52X
static void extdma_done(sf_dma_event_t event, void *user)
{
    unsigned *counter = user;
    *counter += event == SF_DMA_DONE ? 1 : 10;
}

static int check_extdma(void)
{
    static const uint32_t pattern[] = {4, 3, 2, 1};
    static uint32_t dst[6];
    sf_extdma_handle_t engine, other = NULL;
    CHECK(sf_extdma_open(NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_extdma_open(&engine) == SF_OK);
    CHECK(sf_extdma_open(&other) == SF_ERR_BUSY && !other);
    CHECK(sf_extdma_fill(engine, dst, 1, 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_extdma_fill(engine, dst, 1, 7) == SF_ERR_INVALID_ARG);
    CHECK(sf_extdma_fill(engine, (void *)pattern, 1, 4) == SF_ERR_INVALID_ARG);
    CHECK(sf_extdma_copy(engine, dst, NULL, 4) == SF_ERR_INVALID_ARG);
    CHECK(sf_extdma_copy(engine, dst, dst + 1, 8) == SF_ERR_INVALID_ARG);
    CHECK(sf_extdma_copy(engine, dst, (void *)0x50000000, 4) == SF_ERR_INVALID_ARG);
    CHECK(sf_extdma_copy(engine, dst, (char *)pattern + 1, 4) == SF_ERR_INVALID_ARG);
    CHECK(sf_extdma_copy(engine, dst + 1, pattern, sizeof(pattern)) == SF_OK);
    CHECK(dst[0] == 0 && dst[1] == 4 && dst[4] == 1 && dst[5] == 0);
    unsigned completed = 0;
    CHECK(sf_extdma_fill_async(engine, dst, 9, sizeof(dst), NULL, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_extdma_fill_async(engine, dst, 9, sizeof(dst), extdma_done, &completed) == SF_OK);
    CHECK(sf_extdma_fill(engine, dst, 6, sizeof(dst)) == SF_ERR_BUSY);
    CHECK(sf_extdma_close(engine) == SF_ERR_BUSY);
    CHECK(NVIC_GetEnableIRQ(EXTDMA_IRQn) && NVIC_GetPriority(EXTDMA_IRQn) == 5);
    dispatch(EXTDMA_IRQn);
    dispatch(EXTDMA_IRQn);
    CHECK(!NVIC_GetEnableIRQ(EXTDMA_IRQn) && completed == 1 && dst[0] == 9 && dst[5] == 9);
    CHECK(sf_extdma_copy_async(engine, dst, pattern, sizeof(pattern), extdma_done, &completed) ==
          SF_OK);
    dispatch(EXTDMA_IRQn);
    CHECK(completed == 11);
    CHECK(sf_extdma_fill_async(engine, dst, 9, sizeof(dst), extdma_done, &completed) == SF_OK);
    CHECK(sf_extdma_cancel(engine) == SF_OK && sf_extdma_cancel(engine) == SF_OK);
    dispatch(EXTDMA_IRQn);
    CHECK(completed == 11);
    CHECK(sf_extdma_fill(engine, dst, 1, sizeof(dst)) == SF_ERR_TIMEOUT);
    CHECK(sf_extdma_fill(engine, dst, 2, sizeof(dst)) == SF_ERR_IO);
    CHECK(sf_extdma_fill(engine, dst, 3, sizeof(dst)) == SF_OK && dst[5] == 3);
    CHECK(sf_extdma_close(engine) == SF_OK);
    CHECK(sf_extdma_cancel(engine) == SF_ERR_INVALID_STATE);
    return 0;
}
#endif

static int check_identity(void)
{
    sf_chip_uid_t uid = {{0xff}};
    CHECK(sf_efuse_read_uid(NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_efuse_read_uid(&uid) == SF_ERR_TIMEOUT && uid.bytes[0] == 0xff);
    CHECK(sf_efuse_read_uid(&uid) == SF_OK);
    for (unsigned i = 0; i < sizeof(uid.bytes); ++i) {
        CHECK(uid.bytes[i] == 0x10 + i);
    }

    uint8_t bytes[41] = {0xfe};
    bytes[40] = 0xfd;
    CHECK(sf_rng_fill(NULL, 0) == SF_OK);
    CHECK(sf_rng_fill(NULL, 1) == SF_ERR_INVALID_ARG);
    CHECK(sf_rng_fill(bytes + 1, 39) == SF_ERR_TIMEOUT);
    CHECK(sf_rng_fill(bytes + 1, 39) == SF_ERR_IO);
    for (unsigned i = 1; i <= 32; ++i) {
        CHECK(bytes[i] == 0);
    }
    CHECK(sf_rng_fill(bytes + 1, 39) == SF_OK);
    for (unsigned i = 0; i < 39; ++i) {
        CHECK(bytes[i + 1] == 0x40 + i);
    }
    CHECK(bytes[0] == 0xfe && bytes[40] == 0xfd);
    return 0;
}

int sf_app_main(void)
{
#ifdef SF32LB52X
    int ext = check_extdma();
    if (ext) {
        return ext;
    }
#endif
    int identity = check_identity();
    if (identity) {
        return identity;
    }

    sf_gpio_line_t a = {&sf_gpio1, 3}, b = {&sf_gpio1, 42}, invalid = {&sf_gpio1, 64};
    bool state;
    CHECK(sf_gpio_configure(invalid, SF_GPIO_INPUT) == SF_ERR_INVALID_ARG);
#ifdef SF32LB52X
    /* An extended GPIO interrupt already owns this line. */
    sf_gpio_line_t reserved = {&sf_gpio1, 41};
    CHECK(sf_gpio_configure(reserved, SF_GPIO_OUTPUT_HIGH) == SF_ERR_BUSY);
#endif
    CHECK(sf_gpio_configure(a, SF_GPIO_OUTPUT_HIGH) == SF_OK);
    CHECK(sf_gpio_latch(a, &state) == SF_OK && state);
    CHECK(sf_gpio_read(a, &state) == SF_OK && !state);
    CHECK(sf_gpio_write(a, false) == SF_OK && sf_gpio_latch(a, &state) == SF_OK && !state);
    unsigned first = 0, second = 0;
    CHECK(sf_gpio_watch(a, SF_GPIO_RISING, edge, &first) == SF_OK);
    CHECK(sf_gpio_watch(a, SF_GPIO_FALLING, edge, &first) == SF_ERR_BUSY);
    CHECK(sf_gpio_configure(a, SF_GPIO_OUTPUT_LOW) == SF_ERR_BUSY);
    CHECK(sf_gpio_watch(b, SF_GPIO_BOTH, edge, &second) == SF_OK);
    CHECK(sf_gpio_write(b, true) == SF_ERR_INVALID_STATE);
    CHECK(sf_gpio_read(b, &state) == SF_OK && state);
    dispatch(GPIO1_IRQn);
    CHECK(first == 3 && second == 42);
    dispatch(GPIO1_IRQn);
    CHECK(first == 3 && second == 42);
    CHECK(sf_gpio_unwatch(a) == SF_OK && sf_gpio_unwatch(a) == SF_ERR_INVALID_STATE);
    CHECK(NVIC_GetEnableIRQ(GPIO1_IRQn) && NVIC_GetPriority(GPIO1_IRQn) == 5);
    CHECK(sf_gpio_unwatch(b) == SF_OK && !NVIC_GetEnableIRQ(GPIO1_IRQn));
    const char bytes[] = "_123456789";
    uint32_t checksum = 123;
    CHECK(sf_crc_compute(SF_CRC_32_ISO_HDLC, NULL, 1, &checksum) == SF_ERR_INVALID_ARG);
    CHECK(sf_crc_compute(SF_CRC_32_ISO_HDLC, NULL, 0, &checksum) == SF_OK && checksum == 0);
    CHECK(sf_crc_compute(SF_CRC_32_ISO_HDLC, bytes + 1, 9, &checksum) == SF_OK &&
          checksum == 0xcbf43926);
    CHECK(sf_crc_compute(SF_CRC_16_CCITT_FALSE, bytes + 1, 9, &checksum) == SF_OK &&
          checksum == 0x29b1);
    CHECK(sf_crc_compute(SF_CRC_8_SMBUS, bytes + 1, 9, &checksum) == SF_OK && checksum == 0xf4);
    CHECK(sf_crc_compute(SF_CRC_32_ISO_HDLC, bytes + 1, 2, &checksum) == SF_ERR_IO &&
          checksum == 0xf4);
    CHECK(sf_crc_compute(SF_CRC_32_ISO_HDLC, bytes + 1, 3, &checksum) == SF_ERR_TIMEOUT &&
          checksum == 0xf4);
    CHECK(sf_crc_compute(SF_CRC_32_ISO_HDLC, bytes + 1, 3, &checksum) == SF_OK &&
          checksum == 0x884863d2);
    int err = check_watchdog();
    return err ? err : check_timers();
}
