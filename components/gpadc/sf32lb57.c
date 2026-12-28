#include "components/gpadc/internal.h"

const sf_gpadc_controller_t sf_gpadc1 = {.slots = LL_GPADC_SLOT_NUM};

sf_err_t sf_gpadc_hw_timing(ll_gpadc_clock_config_t *clock)
{
    /* The SF32LB57 converter uses a fixed 48 MHz source. */
    *clock = (ll_gpadc_clock_config_t){.conv_width = 100, .samp_width = 95, .data_samp_dly = 3};
    return SF_OK;
}

uint32_t sf_gpadc_hw_enable(sf_gpadc_supply_t supply)
{
    GPADC_TypeDef *regs = hwp_gpadc;
    uint32_t saved = READ_REG(regs->ADC_CFG_REG2);
    uint32_t bias = supply == SF_GPADC_AVDD_1V8 ? GPADC_ADC_CFG_REG1_ANAU_GPADC_EN_V18
                                                : 2u << GPADC_ADC_CFG_REG1_ANAU_GPADC_VSP_Pos;
    MODIFY_REG(regs->ADC_CFG_REG1,
               GPADC_ADC_CFG_REG1_ANAU_GPADC_EN_V18 | GPADC_ADC_CFG_REG1_ANAU_GPADC_VSP, bias);
    ll_gpadc_set_unsigned_result(regs, 1);
    ll_gpadc_set_filter_enable(regs, 0);
    ll_gpadc_enable_ldoref(regs);
    SET_BIT(regs->ADC_CFG_REG2, GPADC_ADC_CFG_REG2_ANAU_GPADC_LDO_SW_EN);
    return saved;
}

void sf_gpadc_hw_restore(uint32_t saved)
{
    WRITE_REG(hwp_gpadc->ADC_CFG_REG2, saved);
    ll_gpadc_disable_ldoref(hwp_gpadc);
}
