#include "components/gpio/port.h"
#include "components/cmsis/cm33.h"
#include "ll_gpio_ex.h"

typedef struct {
    sf_gpio_callback_t callback;
    void *user;
} handler_t;

/* Two 32-bit banks on SF52/57, three on SF58. Linking polling I/O alone omits
 * this entire translation unit. */
#ifdef LL_GPIO1_BANK2
static handler_t handlers[96];
#else
static handler_t handlers[64];
#endif

sf_err_t sf_gpio_watch(sf_gpio_line_t line, sf_gpio_edge_t edge, sf_gpio_callback_t callback,
                       void *user)
{
    if (!sf_gpio_valid(line) || !callback || (unsigned)edge > SF_GPIO_BOTH) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    const uint32_t polarity[] = {LL_GPIO_IRQ_POL_HIGH, LL_GPIO_IRQ_POL_LOW, LL_GPIO_IRQ_POL_BOTH};
    ll_gpio_irq_config_t trigger = {.type = LL_GPIO_IRQ_TYPE_EDGE, .polarity = polarity[edge]};
    uint32_t bit;
    ll_gpio_bank_t *bank = ll_gpio_pa_resolve_bank(line.index, &bit);
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    sf_err_t err = sf_gpio_configure(line, SF_GPIO_INPUT);
    if (err == SF_OK) {
        handlers[line.index] = (handler_t){callback, user};
        ll_gpio_bank_config_irq_trigger(bank, bit, &trigger);
        ll_gpio_bank_clear_irq_pending(bank, bit);
        NVIC_SetPriority(GPIO1_IRQn, 5);
        ll_gpio_bank_enable_irq(bank, bit);
        NVIC_EnableIRQ(GPIO1_IRQn);
    }
    __set_PRIMASK(mask);
    return err;
}

sf_err_t sf_gpio_unwatch(sf_gpio_line_t line)
{
    if (!sf_gpio_valid(line)) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    uint32_t bit;
    ll_gpio_bank_t *bank = ll_gpio_pa_resolve_bank(line.index, &bit);
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    if (!handlers[line.index].callback) {
        __set_PRIMASK(mask);
        return SF_ERR_INVALID_STATE;
    }
    ll_gpio_bank_disable_irq(bank, bit);
    ll_gpio_bank_clear_irq_pending(bank, bit);
    handlers[line.index] = (handler_t){0};
    uint32_t active_ier = LL_GPIO1_BANK0->IER | LL_GPIO1_BANK1->IER;
#ifdef LL_GPIO1_BANK2
    active_ier |= LL_GPIO1_BANK2->IER;
#endif
    if (!active_ier) {
        NVIC_DisableIRQ(GPIO1_IRQn);
        NVIC_ClearPendingIRQ(GPIO1_IRQn);
    }
    __set_PRIMASK(mask);
    return SF_OK;
}

static void dispatch(ll_gpio_bank_t *bank, uint32_t base)
{
    uint32_t pending = ll_gpio_bank_get_irq_pending(bank) & bank->IER;
    while (pending) {
        uint32_t index = (uint32_t)__builtin_ctz(pending);
        uint32_t bit = 1u << index;
        ll_gpio_bank_clear_irq_pending(bank, bit);
        handler_t h = handlers[base + index];
        if (h.callback) {
            h.callback((sf_gpio_line_t){&sf_gpio1, base + index}, h.user);
        }
        pending &= ~bit;
    }
}

void GPIO1_IRQHandler(void)
{
    dispatch(LL_GPIO1_BANK0, 0);
    dispatch(LL_GPIO1_BANK1, 32);
#ifdef LL_GPIO1_BANK2
    dispatch(LL_GPIO1_BANK2, 64);
#endif
}
