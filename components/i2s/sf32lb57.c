#include "components/i2s/internal.h"

static struct sf_i2s first, second;
const sf_i2s_controller_t sf_i2s1 = {hwp_i2s1, SF_GATE_I2S1, 1, false, &first};
const sf_i2s_controller_t sf_i2s2 = {hwp_i2s2, SF_GATE_I2S2, 2, true, &second};

void sf_i2s_select_serial(I2S_TypeDef *regs)
{
    /* Bypass the TDM converters in standard I2S mode. */
    SET_BIT(regs->RX_INTF_CONV, I2S_RX_INTF_CONV_BYPASS);
    if (regs == hwp_i2s2) {
        SET_BIT(regs->TX_INTF_CONV, I2S_TX_INTF_CONV_BYPASS);
    }
}
