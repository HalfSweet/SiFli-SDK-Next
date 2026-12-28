#include "components/atim/atim.h"
#include "components/cmsis/cm33.h"
#include "components/runtime/api.h"
#include "ll_atim.h"
#include <stddef.h>

#define CHECK(test)                                                                                \
    do {                                                                                           \
        if (!(test))                                                                               \
            return __LINE__;                                                                       \
    } while (0)

static struct {
    sf_atim_handle_t owner;
    volatile unsigned updates;
} observation;

static void on_update(sf_atim_handle_t timer, void *user)
{
    if (timer == observation.owner && user == &observation) {
        ++observation.updates;
    }
}

static int check_one_shot(const sf_atim_controller_t *hw, IRQn_Type irq)
{
    const sf_atim_config_t config = {
        .tick_hz = 500000,
        .period_ticks = 75000,
        .one_shot = true,
        .repetition = 9,
        .on_update = on_update,
        .user = &observation,
    };
    observation.updates = 0;
    CHECK(sf_atim_open(hw, &config, &observation.owner) == SF_OK);
    sf_atim_handle_t timer = observation.owner;
    CHECK(sf_atim_pwm_set(timer, 2, 50000) == SF_ERR_NOT_SUPPORTED);
    void (*dispatch)(void) = (void (*)(void))NVIC_GetVector(irq);
    CHECK(sf_atim_start(timer) == SF_OK);
    CHECK(NVIC_GetEnableIRQ(irq) && NVIC_GetPriority(irq) == 5);
    /* Expiration clears CEN before the pending interrupt is delivered. */
    CHECK(sf_atim_start(timer) == SF_ERR_BUSY);
    dispatch();
    dispatch();
    CHECK(observation.updates == 1);
    CHECK(sf_atim_start(timer) == SF_OK);
    CHECK(sf_atim_stop(timer) == SF_OK);
    CHECK(!NVIC_GetEnableIRQ(irq));
    dispatch();
    CHECK(observation.updates == 1);
    CHECK(sf_atim_start(timer) == SF_OK);
    dispatch();
    CHECK(observation.updates == 2);
    CHECK(sf_atim_close(timer) == SF_OK);
    dispatch();
    CHECK(!NVIC_GetEnableIRQ(irq) && observation.updates == 2);
    return 0;
}

static int check_pwm(void)
{
    sf_atim_handle_t pwm, other = NULL;
    sf_atim_config_t config = {.tick_hz = 1000000, .period_ticks = 1, .repetition = 2};
    CHECK(sf_atim_open(&sf_atim1, &config, &other) == SF_ERR_INVALID_ARG);
    config.period_ticks = UINT32_MAX;
    CHECK(sf_atim_open(NULL, &config, &other) == SF_ERR_INVALID_ARG);
    config.tick_hz = 999999;
    CHECK(sf_atim_open(&sf_atim1, &config, &other) == SF_ERR_NOT_SUPPORTED);
    config.tick_hz = 100;
    CHECK(sf_atim_open(&sf_atim1, &config, &other) == SF_ERR_NOT_SUPPORTED);
    config.tick_hz = 1000000;
    CHECK(sf_atim_open(&sf_atim1, &config, &pwm) == SF_OK);
    CHECK(sf_atim_open(&sf_atim1, &config, &other) == SF_ERR_BUSY && !other);
    CHECK(sf_atim_pwm_set(pwm, 0, 100) == SF_ERR_INVALID_ARG);
    CHECK(sf_atim_pwm_set(pwm, 5, 100) == SF_ERR_INVALID_ARG);
    CHECK(sf_atim_pwm_set(pwm, 1, 0) == SF_OK);
    CHECK(sf_atim_pwm_set(pwm, 2, 1u << 31) == SF_OK);
    CHECK(sf_atim_pwm_set(pwm, 3, UINT32_MAX) == SF_OK);
    CHECK(sf_atim_pwm_set(pwm, 4, 100000) == SF_OK);
    CHECK(sf_atim_start(pwm) == SF_OK);
    CHECK(sf_atim_start(pwm) == SF_ERR_BUSY);
    CHECK(sf_atim_pwm_set(pwm, 2, 80000) == SF_OK);
    CHECK(sf_atim_pwm_disable(pwm, 1) == SF_OK);
    CHECK(sf_atim_pwm_set(pwm, 1, 99) == SF_ERR_BUSY);
    uint32_t ticks = 0;
    CHECK(sf_atim_count(pwm, &ticks) == SF_OK && ticks == 0x80000123);
#if defined(SF32LB57X)
    int result = check_one_shot(&sf_atim2, ATIM2_IRQn);
    CHECK(result == 0);
    CHECK(ll_atim_is_enabled(hwp_atim1));
#endif
    CHECK(sf_atim_stop(pwm) == SF_OK);
    CHECK(sf_atim_start(pwm) == SF_OK);
    for (unsigned i = 2; i <= 4; ++i) {
        CHECK(sf_atim_pwm_disable(pwm, i) == SF_OK);
    }
    CHECK(!hwp_atim1->CCER && !hwp_atim1->BDTR);
    CHECK(sf_atim_close(pwm) == SF_OK);
    CHECK(sf_atim_start(pwm) == SF_ERR_INVALID_STATE);
    CHECK(sf_atim_close(pwm) == SF_ERR_INVALID_STATE);
    return 0;
}

static int check_break(void)
{
    sf_atim_handle_t timer;
    const sf_atim_config_t config = {.tick_hz = 1000000, .period_ticks = 1000};
    CHECK(sf_atim_open(&sf_atim1, &config, &timer) == SF_OK);
    CHECK(sf_atim_pwm_set(timer, 1, 1001) == SF_ERR_INVALID_ARG);
    CHECK(sf_atim_pwm_set(timer, 1, 250) == SF_OK);
    CHECK(sf_atim_start(timer) == SF_OK);
    ll_atim_generate_break_event(hwp_atim1);
    CHECK(sf_atim_pwm_set(timer, 1, 500) == SF_ERR_IO);
    CHECK(sf_atim_stop(timer) == SF_OK);
    CHECK(sf_atim_start(timer) == SF_ERR_IO);
    CHECK(sf_atim_close(timer) == SF_OK);
    /* An open starts from a reset timer. */
    CHECK(sf_atim_open(&sf_atim1, &config, &timer) == SF_OK);
    CHECK(sf_atim_pwm_set(timer, 1, 500) == SF_OK);
    CHECK(sf_atim_close(timer) == SF_OK);
    return 0;
}

int sf_app_main(void)
{
    int result = check_pwm();
    if (result) {
        return result;
    }
    result = check_one_shot(&sf_atim1, ATIM1_IRQn);
    return result ? result : check_break();
}
