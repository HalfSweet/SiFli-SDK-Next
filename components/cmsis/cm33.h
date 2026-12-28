#ifndef SF_SILICON_CM33_H
#define SF_SILICON_CM33_H

#include "components/clock/clock.h"

typedef enum {
    NonMaskableInt_IRQn = -14,
    HardFault_IRQn = -13,
    MemoryManagement_IRQn = -12,
    BusFault_IRQn = -11,
    UsageFault_IRQn = -10,
    SecureFault_IRQn = -9,
    SVCall_IRQn = -5,
    DebugMonitor_IRQn = -4,
    PendSV_IRQn = -2,
    SysTick_IRQn = -1,
#define SF_IRQ(number, name) name##_IRQn = number,
#define SF_UNUSED_IRQS(first, last)
#include "components/cmsis/device_irqs.h"
#undef SF_UNUSED_IRQS
#undef SF_IRQ
} IRQn_Type;

typedef void (*VECTOR_TABLE_Type)(void);

#define __VTOR_PRESENT         1u
#define __CM33_REV             SF_CM33_REV
#define __FPU_PRESENT          SF_CM33_FPU
#define __NVIC_PRIO_BITS       3u
#define __MPU_PRESENT          1u
#define __SAUREGION_PRESENT    SF_CM33_SAU
#define __DSP_PRESENT          1u
#define __Vendor_SysTickConfig 0u
#define SystemCoreClock        sf_clock_get_hz(SF_CLOCK_HCLK)
#include "core_cm33.h"

#if defined(SF_CM33_ICACHE)
#define __ICACHE_PRESENT SF_CM33_ICACHE
#define __DCACHE_PRESENT SF_CM33_DCACHE
#include "m-profile/armv7m_cachel1.h"
#endif

extern const VECTOR_TABLE_Type __VECTOR_TABLE[256];
void SystemInit(void);

#endif
