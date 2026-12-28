#include "components/cmsis/cm33.h"
#include "components/runtime/api.h"
#include "components/timer/capture.h"
#include "components/timer/encoder.h"
#include "components/timer/pwm.h"
#include "ll_gptim.h"
#include <stddef.h>

#define CHECK(test)                                                                                \
    do {                                                                                           \
        if (!(test))                                                                               \
            return __LINE__;                                                                       \
    } while (0)

static sf_timer_handle_t owner;
static volatile unsigned wraps;

static void on_update(sf_timer_handle_t timer, void *user)
{
    if (timer == owner && user == &owner) {
        ++wraps;
    }
}

static void inject(GPT_TypeDef *regs, unsigned channel, uint16_t ticks)
{
    ll_gptim_set_counter(regs, ticks);
    ll_gptim_generate_channel_event(regs, channel);
}

static int check_second(void)
{
    sf_timer_handle_t timer;
    sf_timer_config_t base = {.tick_hz = 1000000, .period_ticks = 65536, .one_shot = true};
    sf_capture_config_t config = {.edge = SF_CAPTURE_FALLING};
    CHECK(sf_timer_open(&sf_gptim2, &base, &timer) == SF_OK);
    CHECK(sf_capture_set(timer, 2, &config) == SF_ERR_NOT_SUPPORTED);
    CHECK(sf_timer_close(timer) == SF_OK);

    base.one_shot = false;
    CHECK(sf_timer_open(&sf_gptim2, &base, &timer) == SF_OK);
    CHECK(sf_capture_set(timer, 2, &config) == SF_OK);
    CHECK(sf_timer_start(timer) == SF_OK);
    sf_capture_sample_t sample;
    CHECK(sf_capture_read(timer, 1, &sample) == SF_ERR_INVALID_STATE);
    inject(hwp_gptim2, 2, UINT16_MAX);
    CHECK(sf_capture_read(timer, 2, &sample) == SF_OK);
    CHECK(sample.ticks == UINT16_MAX && !sample.overcapture);
    CHECK(sf_timer_close(timer) == SF_OK);
    CHECK(sf_capture_read(timer, 2, &sample) == SF_ERR_INVALID_STATE);

    /* Reopen for a different use after close with an armed input. */
    base.period_ticks = 100;
    CHECK(sf_timer_open(&sf_gptim2, &base, &timer) == SF_OK);
    CHECK(sf_pwm_set(timer, 2, 25) == SF_OK);
    CHECK(sf_timer_close(timer) == SF_OK);
    return 0;
}

static int check_encoders(void)
{
    const sf_timer_config_t base = {.tick_hz = 1000000, .period_ticks = 1000};
    const sf_encoder_config_t forward = {0};
    const sf_encoder_config_t reverse = {.filter = 15, .reverse = true};
    const sf_encoder_config_t bad = {.filter = 16};
    sf_encoder_handle_t first = NULL, second = NULL;
    sf_timer_handle_t timer;
    uint16_t ticks;
    CHECK(sf_encoder_open(NULL, &forward, &first) == SF_ERR_INVALID_ARG);
    CHECK(sf_encoder_open(&sf_gptim1, NULL, &first) == SF_ERR_INVALID_ARG);
    CHECK(sf_encoder_open(&sf_gptim1, &bad, &first) == SF_ERR_INVALID_ARG);
    CHECK(sf_encoder_open(&sf_gptim1, &forward, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_encoder_read(NULL, &ticks) == SF_ERR_INVALID_ARG);
    CHECK(sf_encoder_close(NULL) == SF_ERR_INVALID_ARG);

    /* Even a stopped timer owns the whole controller. */
    CHECK(sf_timer_open(&sf_gptim1, &base, &timer) == SF_OK);
    CHECK(sf_encoder_open(&sf_gptim1, &forward, &first) == SF_ERR_BUSY && !first);
    CHECK(sf_timer_close(timer) == SF_OK);
    CHECK(sf_encoder_open(&sf_gptim1, &forward, &first) == SF_OK);
    CHECK(sf_encoder_open(&sf_gptim1, &reverse, &second) == SF_ERR_BUSY && !second);
    CHECK(sf_encoder_open(&sf_gptim2, &reverse, &second) == SF_OK);
    CHECK(!NVIC_GetEnableIRQ(GPTIM1_IRQn) && !NVIC_GetEnableIRQ(GPTIM2_IRQn));
    CHECK(sf_timer_open(&sf_gptim1, &base, &timer) == SF_ERR_BUSY);
    CHECK(sf_timer_open(&sf_gptim2, &base, &timer) == SF_ERR_BUSY);
    CHECK(sf_encoder_read(first, NULL) == SF_ERR_INVALID_ARG);

    /* The model applies identical bursts of quadrature edges to both inputs.
     * A reversed channel changes their sign, including across zero. */
    CHECK(sf_encoder_read(first, &ticks) == SF_OK && ticks == 0);
    CHECK(sf_encoder_read(second, &ticks) == SF_OK && ticks == 0);
    CHECK(sf_encoder_read(first, &ticks) == SF_OK && ticks == UINT16_MAX);
    CHECK(sf_encoder_read(second, &ticks) == SF_OK && ticks == 1);
    CHECK(sf_encoder_read(first, &ticks) == SF_OK && ticks == 2);
    CHECK(sf_encoder_read(second, &ticks) == SF_OK && ticks == UINT16_MAX - 1);
    CHECK(sf_encoder_close(first) == SF_OK);
    CHECK(sf_encoder_read(first, &ticks) == SF_ERR_INVALID_STATE && ticks == UINT16_MAX - 1);
    CHECK(sf_encoder_close(first) == SF_ERR_INVALID_STATE);

    CHECK(sf_timer_open(&sf_gptim1, &base, &timer) == SF_OK);
    CHECK(sf_timer_start(timer) == SF_OK);
    CHECK(sf_encoder_read(first, &ticks) == SF_ERR_INVALID_STATE && ticks == UINT16_MAX - 1);
    CHECK(sf_timer_count(timer, &ticks) == SF_OK && ticks == 0);
    CHECK(sf_encoder_read(second, &ticks) == SF_OK && ticks == UINT16_MAX - 5);
    CHECK(sf_encoder_close(second) == SF_OK);
    CHECK(sf_timer_close(timer) == SF_OK);
    return 0;
}

int sf_app_main(void)
{
    const sf_timer_config_t base = {
        .tick_hz = 1000000,
        .period_ticks = 10000,
        .on_update = on_update,
        .user = &owner,
    };
    sf_capture_config_t config[] = {
        {.edge = SF_CAPTURE_RISING},
        {.edge = SF_CAPTURE_FALLING, .divider = 2, .filter = 5},
        {.edge = SF_CAPTURE_BOTH, .divider = 4, .filter = 8},
        {.edge = SF_CAPTURE_RISING, .divider = 8, .filter = 15},
    };
    sf_capture_sample_t sample = {.ticks = 777, .overcapture = true};
    CHECK(sf_timer_open(&sf_gptim1, &base, &owner) == SF_OK);
    CHECK(sf_capture_set(NULL, 1, config) == SF_ERR_INVALID_ARG);
    CHECK(sf_capture_set(owner, 1, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_capture_set(owner, 0, config) == SF_ERR_INVALID_ARG);
    CHECK(sf_capture_set(owner, 5, config) == SF_ERR_INVALID_ARG);
    CHECK(sf_capture_disable(owner, 5) == SF_ERR_INVALID_ARG);
    CHECK(sf_capture_read(owner, 0, &sample) == SF_ERR_INVALID_ARG);
    CHECK(sf_capture_read(owner, 1, NULL) == SF_ERR_INVALID_ARG);
    sf_capture_config_t bad = {.edge = (sf_capture_edge_t)-1};
    CHECK(sf_capture_set(owner, 1, &bad) == SF_ERR_INVALID_ARG);
    bad = (sf_capture_config_t){.filter = 16};
    CHECK(sf_capture_set(owner, 1, &bad) == SF_ERR_INVALID_ARG);
    bad = (sf_capture_config_t){.divider = 3};
    CHECK(sf_capture_set(owner, 1, &bad) == SF_ERR_INVALID_ARG);
    CHECK(sf_pwm_set(owner, 1, 3000) == SF_OK);
    CHECK(sf_capture_set(owner, 2, config) == SF_ERR_BUSY);
    CHECK(sf_capture_disable(owner, 1) == SF_ERR_BUSY);
    CHECK(sf_pwm_disable(owner, 1) == SF_OK);
    CHECK(sf_capture_set(owner, 1, &config[2]) == SF_OK);
    CHECK(sf_pwm_set(owner, 3, 3000) == SF_ERR_BUSY);
    for (unsigned i = 1; i <= 4; ++i) {
        CHECK(sf_capture_set(owner, i, &config[i - 1]) == SF_OK);
    }
    CHECK(sf_capture_read(owner, 1, &sample) == SF_ERR_INVALID_STATE);
    CHECK(sf_timer_start(owner) == SF_OK);
    CHECK(sf_capture_set(owner, 1, config) == SF_ERR_BUSY);
    CHECK(sf_capture_disable(owner, 3) == SF_ERR_BUSY);
    CHECK(sf_pwm_disable(owner, 1) == SF_ERR_BUSY);
    CHECK(sf_capture_read(owner, 1, &sample) == SF_ERR_BUSY);
    CHECK(sample.ticks == 777 && sample.overcapture);

    inject(hwp_gptim1, 1, 9991);
    inject(hwp_gptim1, 4, 9999);
    inject(hwp_gptim1, 4, 0);
    inject(hwp_gptim1, 2, 10);
    inject(hwp_gptim1, 3, 20);
    int result = check_second();
    if (result) {
        return result;
    }
    CHECK(sf_capture_read(owner, 1, &sample) == SF_OK);
    CHECK(sample.ticks == 9991 && !sample.overcapture);
    void (*dispatch)(void) = (void (*)(void))NVIC_GetVector(GPTIM1_IRQn);
    dispatch();
    dispatch();
    CHECK(wraps == 1);
    CHECK(sf_capture_read(owner, 4, &sample) == SF_OK);
    CHECK(sample.ticks == 0 && sample.overcapture);
    CHECK(sf_capture_read(owner, 4, &sample) == SF_ERR_BUSY);
    CHECK(sf_capture_read(owner, 2, &sample) == SF_OK);
    CHECK(sample.ticks == 10 && !sample.overcapture);
    CHECK(sf_capture_read(owner, 3, &sample) == SF_OK);
    CHECK(sample.ticks == 20 && !sample.overcapture);
    /* A second event arrives immediately after the first CCR3 read. */
    CHECK(sf_capture_read(owner, 3, &sample) == SF_OK);
    CHECK(sample.ticks == 21 && !sample.overcapture);
    inject(hwp_gptim1, 4, 30);
    CHECK(sf_capture_read(owner, 4, &sample) == SF_OK);
    CHECK(sample.ticks == 30 && !sample.overcapture);

    inject(hwp_gptim1, 1, 33);
    CHECK(sf_timer_stop(owner) == SF_OK);
    CHECK(sf_timer_start(owner) == SF_OK);
    CHECK(sf_capture_read(owner, 1, &sample) == SF_ERR_BUSY);
    CHECK(sf_timer_stop(owner) == SF_OK);
    for (unsigned i = 1; i <= 4; ++i) {
        CHECK(sf_capture_disable(owner, i) == SF_OK);
    }
    CHECK(sf_pwm_set(owner, 3, 5000) == SF_OK);
    CHECK(sf_timer_start(owner) == SF_OK);
    CHECK(sf_timer_close(owner) == SF_OK);
    return check_encoders();
}
