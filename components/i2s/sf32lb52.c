#include "components/i2s/internal.h"

static struct sf_i2s first;
const sf_i2s_controller_t sf_i2s1 = {hwp_i2s1, SF_GATE_I2S1, 1, true, &first};

void sf_i2s_select_serial(I2S_TypeDef *regs)
{
    /* The 52 has no TDM interface converters. */
    (void)regs;
}
