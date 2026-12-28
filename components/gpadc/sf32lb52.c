#include "components/gpadc/internal.h"
#include "components/analog/internal.h"

const sf_gpadc_controller_t sf_gpadc1 = {.slots = 8};

sf_err_t sf_gpadc_hw_timing(ll_gpadc_clock_config_t *clock)
{
    /* Scale the 36 MHz characterization timings to the live PCLK1. */
    uint32_t khz = sf_analog_pclk_hz() / 1000;
    uint32_t conv = (76 * khz + 18000) / 36000;
    uint32_t sample = (74 * khz + 18000) / 36000;
    uint32_t delay = (2 * khz + 18000) / 36000;
    if (!conv || conv > 256 || sample <= delay || delay > 15) {
        return SF_ERR_NOT_SUPPORTED;
    }
    *clock = (ll_gpadc_clock_config_t){
        .conv_width = conv - 1, .samp_width = sample - delay - 1, .data_samp_dly = delay};
    return SF_OK;
}

uint32_t sf_gpadc_hw_enable(sf_gpadc_supply_t supply)
{
    uint32_t bias = supply == SF_GPADC_AVDD_1V8 ? (8u << GPADC_ADC_CFG_REG1_ANAU_GPADC_CMM_Pos) |
                                                      GPADC_ADC_CFG_REG1_ANAU_GPADC_EN_V18
                                                : (16u << GPADC_ADC_CFG_REG1_ANAU_GPADC_CMM_Pos) |
                                                      (2u << GPADC_ADC_CFG_REG1_ANAU_GPADC_VSP_Pos);
    MODIFY_REG(hwp_gpadc->ADC_CFG_REG1,
               GPADC_ADC_CFG_REG1_ANAU_GPADC_VSP | GPADC_ADC_CFG_REG1_ANAU_GPADC_CMM |
                   GPADC_ADC_CFG_REG1_ANAU_GPADC_EN_V18,
               bias);
    ll_gpadc_enable_ldoref(hwp_gpadc);
    return 0;
}

void sf_gpadc_hw_restore(uint32_t saved)
{
    (void)saved;
    ll_gpadc_disable_ldoref(hwp_gpadc);
}
