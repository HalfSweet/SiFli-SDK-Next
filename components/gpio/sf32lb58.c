#include "components/clock/gate.h"
#include "components/gpio/port.h"
#include "ll_gpio_ex.h"

const sf_gpio_port_t sf_gpio1 = {.count = 94};

static volatile uint32_t *ext_ier(uint32_t index)
{
    if (index < 32U) {
        return &hwp_gpio1->IER0_EXT;
    }
    if (index < 64U) {
        return &hwp_gpio1->IER1_EXT;
    }
    return &hwp_gpio1->IER2_EXT;
}

static volatile uint32_t *ext_iecr(uint32_t index)
{
    if (index < 32U) {
        return &hwp_gpio1->IECR0_EXT;
    }
    if (index < 64U) {
        return &hwp_gpio1->IECR1_EXT;
    }
    return &hwp_gpio1->IECR2_EXT;
}

static volatile uint32_t *ext_isr(uint32_t index)
{
    if (index < 32U) {
        return &hwp_gpio1->ISR0_EXT;
    }
    if (index < 64U) {
        return &hwp_gpio1->ISR1_EXT;
    }
    return &hwp_gpio1->ISR2_EXT;
}

sf_err_t sf_gpio_configure(sf_gpio_line_t line, sf_gpio_mode_t mode)
{
    if (!sf_gpio_valid(line) || (unsigned)mode > SF_GPIO_OUTPUT_HIGH) {
        return SF_ERR_INVALID_ARG;
    }
    sf_clock_enable(SF_GATE_GPIO1);
    uint32_t bit;
    ll_gpio_bank_t *bank = ll_gpio_pa_resolve_bank(line.index, &bit);
    if (ll_gpio_bank_is_irq_enabled(bank, bit) || (*ext_ier(line.index) & bit)) {
        return SF_ERR_BUSY;
    }
    ll_gpio_bank_disable_output(bank, bit);
    ll_gpio_bank_disable_irq(bank, bit);
    WRITE_REG(*ext_iecr(line.index), bit);
    ll_gpio_bank_clear_irq_pending(bank, bit);
    WRITE_REG(*ext_isr(line.index), bit);
    WRITE_REG(bank->IPHCR, bit);
    WRITE_REG(bank->IPLCR, bit);
    if (mode != SF_GPIO_INPUT) {
        if (mode == SF_GPIO_OUTPUT_HIGH) {
            ll_gpio_bank_set_high(bank, bit);
        } else {
            ll_gpio_bank_set_low(bank, bit);
        }
        ll_gpio_bank_enable_output(bank, bit);
    }
    return SF_OK;
}

sf_err_t sf_gpio_write(sf_gpio_line_t line, bool high)
{
    if (!sf_gpio_valid(line)) {
        return SF_ERR_INVALID_ARG;
    }
    uint32_t bit;
    ll_gpio_bank_t *bank = ll_gpio_pa_resolve_bank(line.index, &bit);
    if (!ll_gpio_bank_is_output_enabled(bank, bit)) {
        return SF_ERR_INVALID_STATE;
    }
    if (high) {
        ll_gpio_bank_set_high(bank, bit);
    } else {
        ll_gpio_bank_set_low(bank, bit);
    }
    return SF_OK;
}

sf_err_t sf_gpio_read(sf_gpio_line_t line, bool *high)
{
    if (!sf_gpio_valid(line) || !high) {
        return SF_ERR_INVALID_ARG;
    }
    *high = ll_gpio_pa_is_input_high(line.index) != 0;
    return SF_OK;
}

sf_err_t sf_gpio_latch(sf_gpio_line_t line, bool *high)
{
    if (!sf_gpio_valid(line) || !high) {
        return SF_ERR_INVALID_ARG;
    }
    *high = ll_gpio_pa_is_output_high(line.index) != 0;
    return SF_OK;
}
