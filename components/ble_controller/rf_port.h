/* Private dependencies of SiFli's SF32LB57 RF calibration algorithm. */
#pragma once

#include "register.h"
#include <stddef.h>

#define LCPU_RF_CONFIG_START_ADDR 0x20413900u

void rf_delay_us(unsigned us);
void rf_reset(void);
void rf_set_div(int div, int pdiv1, int pdiv2);
int rf_read_trim(unsigned bits, void *data, unsigned size);
void *rf_allocate(size_t bytes);
_Noreturn void rf_abort(void);
void rf_check_deadline(void);

#define HAL_Delay_us             rf_delay_us
#define HAL_RCC_ResetBluetoothRF rf_reset
#define HAL_RCC_LCPU_SetDiv      rf_set_div
/* SF32LB57 has no EFUSEC_TIMR setup step. */
#define HAL_EFUSE_Init() 0
#define HAL_EFUSE_Read   rf_read_trim
#define HAL_ASSERT(check)                                                                          \
    do {                                                                                           \
        if (!(check))                                                                              \
            rf_abort();                                                                            \
    } while (0)
#define RF_WAIT(check)                                                                             \
    do {                                                                                           \
        while (!(check))                                                                           \
            rf_check_deadline();                                                                   \
    } while (0)
#define malloc  rf_allocate
#define free(p) ((void)(p))
