#include "components/gpadc/internal.h"
#include "components/analog/internal.h"
#include "components/clock/gate.h"
#include "components/driver/port.h"
#include "components/runtime/time.h"

struct sf_gpadc {
    sf_driver_port_t port;
    sf_gpadc_supply_t supply;
    ll_gpadc_clock_config_t timing;
};

static struct sf_gpadc unit;

sf_err_t sf_gpadc_open(const sf_gpadc_controller_t *controller, const sf_gpadc_config_t *config,
                       sf_gpadc_handle_t *out)
{
    if (controller != &sf_gpadc1 || !config || !out ||
        (unsigned)config->supply > SF_GPADC_AVDD_1V8) {
        return SF_ERR_INVALID_ARG;
    }
    sf_analog_guard_t guard;
    sf_err_t err = sf_analog_acquire(&guard, SF_GATE_GPADC);
    if (err == SF_OK) {
        ll_gpadc_clock_config_t timing;
        err = sf_gpadc_hw_timing(&timing);
        if (err == SF_OK) {
            err = sf_driver_port_claim(&unit.port, 1);
        }
        if (err == SF_OK) {
            unit.supply = config->supply;
            *out = &unit;
        }
        sf_analog_release(&guard);
    }
    return err;
}

static sf_err_t lock(sf_gpadc_handle_t adc)
{
    if (adc != &unit) {
        return SF_ERR_INVALID_ARG;
    }
    return __get_IPSR() ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&adc->port, 0);
}

static sf_err_t scan(sf_gpadc_handle_t adc, sf_analog_guard_t *guard,
                     const sf_gpadc_channel_t *channels, size_t count, uint16_t *out)
{
    GPADC_TypeDef *regs = hwp_gpadc;
    uint32_t ctrl = READ_REG(regs->ADC_CTRL_REG), ctrl2 = READ_REG(regs->ADC_CTRL_REG2);
    uint32_t cfg = READ_REG(regs->ADC_CFG_REG1);
    uint32_t interrupt = READ_BIT(regs->GPADC_IRQ, GPADC_GPADC_IRQ_GPADC_IMR);
    uint32_t slots[(offsetof(GPADC_TypeDef, ADC_RDATA0) - offsetof(GPADC_TypeDef, ADC_SLOT0_REG)) /
                   sizeof(uint32_t)];
    bool vbat = false;
    ll_gpadc_disable_it_eoc(regs);
    CLEAR_BIT(regs->ADC_CTRL_REG, GPADC_ADC_CTRL_REG_CHNL_SEL_FRC_EN | GPADC_ADC_CTRL_REG_DMA_EN |
                                      GPADC_ADC_CTRL_REG_GPIO_TRIG_EN |
                                      GPADC_ADC_CTRL_REG_TIMER_TRIG_EN);
    const ll_gpadc_mode_config_t mode = {.op_mode = LL_GPADC_OP_MODE_SINGLE, .init_time = 8};
    ll_gpadc_config_mode(regs, &mode);
    ll_gpadc_config_clock(regs, &adc->timing);
    for (unsigned i = 0; i < sf_gpadc1.slots; ++i) {
        slots[i] = READ_REG((&regs->ADC_SLOT0_REG)[i]);
        ll_gpadc_slot_config_t slot = {0};
        if (i < count) {
            bool internal = channels[i] == SF_GPADC_VBAT;
            vbat |= internal;
            slot.slot_enable = 1;
            slot.p_channel = internal ? sf_gpadc1.slots - 1 : (unsigned)channels[i];
        }
        ll_gpadc_config_slot(regs, i, &slot);
    }
    sf_analog_power(guard, vbat);
    SET_BIT(regs->ADC_CFG_REG1, GPADC_ADC_CFG_REG1_ANAU_GPADC_SE);
    uint32_t extra = sf_gpadc_hw_enable(adc->supply);
    CLEAR_BIT(regs->ADC_CFG_REG1, GPADC_ADC_CFG_REG1_ANAU_GPADC_MUTE);
    /* The reference and the converter each need 200 us to settle. Two
     * ticks cover the first fractional tick even at an RTOS tick edge. */
    sf_sleep_ms(2);
    ll_gpadc_enable_core(regs);
    sf_sleep_ms(2);
    ll_gpadc_clear_flag_irq(regs);
    ll_gpadc_request_start(regs);

    sf_err_t err = SF_ERR_TIMEOUT;
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        if (ll_gpadc_is_active_flag_irq_raw(regs)) {
            for (unsigned i = 0; i < count; ++i) {
                out[i] = ll_gpadc_get_slot_data(regs, i);
            }
            err = SF_OK;
            break;
        }
        if (attempt < 3) {
            sf_sleep_ms(1);
        }
    }
    if (err != SF_OK) {
        /* A timed-out conversion must not complete during a later scan. */
        sf_clock_reset(SF_GATE_GPADC);
    }
    ll_gpadc_disable_core(regs);
    SET_BIT(regs->ADC_CFG_REG1, GPADC_ADC_CFG_REG1_ANAU_GPADC_MUTE);
    sf_gpadc_hw_restore(extra);
    WRITE_REG(regs->ADC_CFG_REG1, cfg);
    for (unsigned i = 0; i < sf_gpadc1.slots; ++i) {
        WRITE_REG((&regs->ADC_SLOT0_REG)[i], slots[i]);
    }
    WRITE_REG(regs->ADC_CTRL_REG2, ctrl2);
    WRITE_REG(regs->ADC_CTRL_REG, ctrl);
    WRITE_REG(regs->GPADC_IRQ, interrupt | GPADC_GPADC_IRQ_GPADC_ICR);
    return err;
}

sf_err_t sf_gpadc_scan(sf_gpadc_handle_t adc, const sf_gpadc_channel_t *channels, size_t count,
                       uint16_t *out)
{
    if (!channels || !count || count > sf_gpadc1.slots || !out) {
        return SF_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < count; ++i) {
        if ((unsigned)channels[i] >= sf_gpadc1.slots - 1 && channels[i] != SF_GPADC_VBAT) {
            return SF_ERR_INVALID_ARG;
        }
    }
    sf_err_t err = lock(adc);
    if (err == SF_OK) {
        sf_analog_guard_t guard;
        err = sf_analog_acquire(&guard, SF_GATE_GPADC);
        if (err == SF_OK) {
            /* HCLK stays as it is until the release. */
            err = sf_gpadc_hw_timing(&adc->timing);
            if (err == SF_OK) {
                err = scan(adc, &guard, channels, count, out);
            }
            sf_analog_release(&guard);
        }
        sf_driver_port_unlock(&adc->port);
    }
    return err;
}

sf_err_t sf_gpadc_read(sf_gpadc_handle_t adc, sf_gpadc_channel_t channel, uint16_t *out)
{
    return sf_gpadc_scan(adc, &channel, 1, out);
}

sf_err_t sf_gpadc_close(sf_gpadc_handle_t adc)
{
    sf_err_t err = lock(adc);
    if (err == SF_OK) {
        sf_driver_port_unlock(&adc->port);
        sf_driver_port_release(&adc->port);
    }
    return err;
}
