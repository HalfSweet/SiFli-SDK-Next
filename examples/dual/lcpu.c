/* Standalone LCPU SRAM startup probe. No radio ROM, HCPU BSP or scheduler. */
#include "components/cmsis/cm33.h"

_Static_assert(__FPU_PRESENT == 0 && __SAUREGION_PRESENT == 0, "select the SF32LB57 LCPU platform");

static volatile uint32_t cookie = 0x4c435055u;
volatile uint32_t lcpu_vector;
volatile uint32_t lcpu_result;

_Noreturn void sf_entry(void)
{
    const uint32_t initial_bss = lcpu_result;
    lcpu_vector = SCB->VTOR;
    lcpu_result = (initial_bss == 0 && cookie == 0x4c435055u) ? cookie : UINT32_MAX;
    for (;;) {
        __WFI();
    }
}
