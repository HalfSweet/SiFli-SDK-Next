#include "components/pdm/internal.h"

static struct sf_pdm first;
const sf_pdm_controller_t sf_pdm1 = {hwp_pdm1, SF_GATE_PDM1, 1, &first};

void sf_pdm_configure_filters(PDM_TypeDef *regs, uint32_t hz)
{
    /* Fs = 9.6 MHz / divider / SINC / LPF decimation. */
    ll_pdm_set_clock_div(regs, hz == 16000 || hz == 32000 ? 6 : 4);
    ll_pdm_set_sinc_rate(regs, hz == 8000 ? 75 : hz == 16000 ? 50 : 25);
    ll_pdm_set_sinc_order(regs, hz == 48000);
    ll_pdm_set_shift(regs, 0);
    ll_pdm_lpf_enable(regs);
    if (hz == 8000) {
        ll_pdm_lpf_ds_enable(regs); /* /4 */
    } else {
        ll_pdm_lpf_ds_disable(regs); /* /2 */
    }
}
