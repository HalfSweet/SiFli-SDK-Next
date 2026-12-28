#include "components/ptc/ptc.h"
#include "components/clock/clock.h"
#include "components/clock/gate.h"
#include "components/driver/port.h"
#include "ll_ptc.h"

enum { COUNTERS = 4 };

struct sf_ptc_controller {
    PTC_TypeDef *regs;
};

struct sf_ptc_counter {
    sf_driver_port_t port;
    bool attached;
    sf_clock_client_t clock;
};

const sf_ptc_controller_t sf_ptc1 = {hwp_ptc1};
static struct sf_ptc_counter counters[COUNTERS];
static unsigned claimed;

/* SiFli-SDK drivers/Include/bf0_hal_ptc.h, SF32LB52X PTC 1 triggers.
 * In particular, selectors 11..13 are reserved on this family. */
static const uint8_t selectors[] = {
    [SF_PTC_GPTIM1_UPDATE] = 2, [SF_PTC_GPTIM1_CH1] = 4,    [SF_PTC_GPTIM1_CH2] = 5,
    [SF_PTC_GPTIM1_CH3] = 6,    [SF_PTC_GPTIM1_CH4] = 7,    [SF_PTC_GPTIM2_UPDATE] = 8,
    [SF_PTC_GPTIM2_CH1] = 10,   [SF_PTC_BTIM1_UPDATE] = 14, [SF_PTC_BTIM2_UPDATE] = 15,
    [SF_PTC_ATIM1_UPDATE] = 16, [SF_PTC_ATIM1_CH1] = 18,    [SF_PTC_ATIM1_CH2] = 19,
    [SF_PTC_ATIM1_CH3] = 20,    [SF_PTC_ATIM1_CH4] = 21,
};

/* A timer on PCLK1 reloads its prescaler with an update event when HCLK changes, and
 * the counter would include it. GPTIM2 and BTIM2 have a fixed clock. */
static bool follows_hclk(sf_ptc_event_t event)
{
    return event != SF_PTC_GPTIM2_UPDATE && event != SF_PTC_GPTIM2_CH1 &&
           event != SF_PTC_BTIM2_UPDATE;
}

static volatile uint32_t *task_reg(volatile uint32_t *first, unsigned index)
{
    return (volatile uint32_t *)((uintptr_t)first +
                                 sizeof(uint32_t) * ll_ptc_task_word_offset(index));
}

/* The first counter turns PTC1 on, and the last one turns it off. */
static void claim(unsigned index, bool on)
{
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    if (on && !claimed) {
        sf_clock_enable(SF_GATE_PTC1);
        sf_clock_reset(SF_GATE_PTC1);
    }
    claimed = on ? claimed | (1u << index) : claimed & ~(1u << index);
    if (!claimed) {
        sf_clock_disable(SF_GATE_PTC1);
    }
    __set_PRIMASK(mask);
}

sf_err_t sf_ptc_open(const sf_ptc_controller_t *controller, const sf_ptc_config_t *config,
                     sf_ptc_handle_t *out)
{
    if (controller != &sf_ptc1 || !config || !out || !config->channel ||
        config->channel > COUNTERS || (unsigned)config->event >= sizeof(selectors) ||
        !selectors[config->event]) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    unsigned index = config->channel - 1;
    sf_ptc_handle_t counter = &counters[index];
    sf_err_t err = sf_driver_port_claim(&counter->port, config->channel);
    if (err != SF_OK) {
        return err;
    }
    counter->attached = follows_hclk(config->event);
    if (counter->attached) {
        counter->clock = (sf_clock_client_t){.prepare = sf_clock_refuse};
        err = sf_clock_attach(&counter->clock);
        if (err != SF_OK) {
            sf_driver_port_release(&counter->port);
            return err;
        }
    }
    claim(index, true);

    PTC_TypeDef *regs = controller->regs;
    ll_ptc_set_mem(regs, config->channel, 0);
    uintptr_t destination = (uintptr_t)&regs->MEM1 + index * sizeof(uint32_t);
    ll_ptc_set_task_addr(regs, index, destination);
    ll_ptc_set_task_data(regs, index, 1);
    /* Arm trigger and ADD together, only after the internal target is valid. */
    *task_reg(&regs->TCR1, index) = (LL_PTC_OP_ADD << PTC_TCR1_OP_Pos) | selectors[config->event];
    *out = counter;
    return SF_OK;
}

static sf_err_t lock(sf_ptc_handle_t counter)
{
    for (unsigned i = 0; i < COUNTERS; ++i) {
        if (counter == &counters[i]) {
            return __get_IPSR() ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&counter->port, 0);
        }
    }
    return SF_ERR_INVALID_ARG;
}

sf_err_t sf_ptc_count(sf_ptc_handle_t counter, uint32_t *count)
{
    if (!count) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(counter);
    if (err == SF_OK) {
        unsigned channel = counter->port.number;
        uint32_t sample = ll_ptc_get_mem(sf_ptc1.regs, channel);
        if (ll_ptc_is_active_flag_te(sf_ptc1.regs, channel - 1)) {
            err = SF_ERR_IO;
        } else {
            *count = sample;
        }
        sf_driver_port_unlock(&counter->port);
    }
    return err;
}

sf_err_t sf_ptc_close(sf_ptc_handle_t counter)
{
    sf_err_t err = lock(counter);
    if (err != SF_OK) {
        return err;
    }
    PTC_TypeDef *regs = sf_ptc1.regs;
    unsigned channel = counter->port.number;
    unsigned index = channel - 1;
    *task_reg(&regs->TCR1, index) = 0;
    __DSB();
    ll_ptc_set_task_data(regs, index, 0);
    ll_ptc_set_task_addr(regs, index, 0);
    /* Error acknowledgement is global. Only clear our own completion bit. */
    ll_ptc_clear_flag_tc(regs, index);
    claim(index, false);
    if (counter->attached) {
        sf_clock_detach(&counter->clock);
    }
    sf_driver_port_unlock(&counter->port);
    sf_driver_port_release(&counter->port);
    return SF_OK;
}
