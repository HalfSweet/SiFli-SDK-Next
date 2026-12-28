#include "components/pdm/internal.h"

static struct sf_pdm first, second;
const sf_pdm_controller_t sf_pdm1 = {hwp_pdm1, SF_GATE_PDM1, 1, &first};
const sf_pdm_controller_t sf_pdm2 = {hwp_pdm2, SF_GATE_PDM2, 2, &second};

void sf_pdm_configure_filters(PDM_TypeDef *regs, uint32_t hz)
{
    /* The 57 uses cascaded half-band filters. Each active stage halves Fs. */
    bool high = hz >= 32000;
    ll_pdm_set_clock_div(regs, hz == 32000 ? 6 : 4);
    ll_pdm_set_sinc_rate(regs, high ? 25 : 75);
    ll_pdm_set_sinc_order(regs, high);
    ll_pdm_set_comp_filter_bypass(regs, 0);
    ll_pdm_set_comp_filter_coeff_sel(regs, high);
    ll_pdm_set_hbf1_bypass(regs, 0);
    ll_pdm_set_hbf1_gain_enable(regs, !high);
    ll_pdm_set_hbf2_bypass(regs, hz != 8000);
    ll_pdm_set_hbf2_gain_enable(regs, 0);
}
