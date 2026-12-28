#ifndef SF_WDT_INTERNAL_H
#define SF_WDT_INTERNAL_H
#include "components/wdt/wdt.h"
#include "ll_wdt.h"
#include <stdbool.h>

struct sf_wdt_controller {
    WDT_TypeDef *regs;
};

sf_err_t sf_wdt_hw_prepare(WDT_TypeDef *regs, uint32_t timeout);
sf_err_t sf_wdt_hw_command(WDT_TypeDef *regs, bool run);
#endif
