#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "ll_rcc.h"

/* The definitions of SF32LB57 give bit 24 for PDM2 in ESR1 and ECR1. The chip uses
 * bit 26, as in ENR1. */
#define CHECK(group, module)                                                                       \
    _Static_assert(SF_GATE_##module == 32 * (group - 1) + HPSYS_RCC_ENR##group##_##module##_Pos && \
                       SF_GATE_##module ==                                                         \
                           32 * (group - 1) + HPSYS_RCC_RSTR##group##_##module##_Pos,              \
                   #module)
CHECK(1, DMAC1);
CHECK(1, MAILBOX1);
CHECK(1, PINMUX1);
CHECK(1, USART2);
CHECK(1, EZIP1);
CHECK(1, EPIC);
CHECK(1, LCDC1);
CHECK(1, I2S1);
CHECK(1, SYSCFG1);
CHECK(1, EFUSEC);
CHECK(1, AES);
CHECK(1, CRC1);
CHECK(1, TRNG);
CHECK(1, GPTIM1);
CHECK(1, GPTIM2);
CHECK(1, BTIM1);
CHECK(1, BTIM2);
CHECK(1, SPI1);
CHECK(1, SPI2);
CHECK(1, PDM1);
CHECK(1, I2C1);
CHECK(1, I2C2);
CHECK(2, GPIO1);
CHECK(2, MPI1);
CHECK(2, MPI2);
CHECK(2, SDMMC1);
CHECK(2, USBC);
CHECK(2, I2C3);
CHECK(2, ATIM1);
CHECK(2, USART3);
CHECK(2, AUDCODEC);
CHECK(2, AUDPRC);
#ifndef SF32LB58X
CHECK(2, GPADC);
#endif
CHECK(2, I2C4);
#ifdef SF32LB52X
CHECK(1, EXTDMA);
CHECK(1, PTC1);
CHECK(2, TSEN);
#elif defined(SF32LB58X)
CHECK(1, I2S2);
CHECK(1, EXTDMA);
CHECK(1, DMAC2);
CHECK(1, NNACC1);
CHECK(1, PDM2);
CHECK(1, DSIHOST);
CHECK(1, DSIPHY);
CHECK(1, PTC1);
CHECK(2, MPI3);
CHECK(2, MPI4);
CHECK(2, SDMMC2);
CHECK(2, ATIM2);
CHECK(2, EZIP2);
CHECK(2, CAN1);
CHECK(2, CAN2);
CHECK(2, GPU);
CHECK(2, JENC);
CHECK(2, JDEC);
CHECK(2, ACPU);
#else
CHECK(1, I2S2);
CHECK(1, PWM1);
CHECK(1, PDM2);
CHECK(1, PTM1);
CHECK(2, MPI3);
CHECK(2, SDMMC2);
CHECK(2, ATIM2);
CHECK(2, DCMI);
CHECK(2, CAN1);
CHECK(2, CAN2);
CHECK(2, JPEGD);
#endif

void sf_clock_enable(sf_gate_t gate)
{
    ll_rcc_set_enable_clock(hwp_hpsys_rcc, gate / 32, 1u << (gate % 32));
    __DSB();
}

void sf_clock_disable(sf_gate_t gate)
{
    __DSB();
    ll_rcc_clear_enable_clock(hwp_hpsys_rcc, gate / 32, 1u << (gate % 32));
}

void sf_clock_reset(sf_gate_t gate)
{
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    ll_rcc_reset_module(hwp_hpsys_rcc, gate / 32, 1u << (gate % 32));
    __DSB();
    ll_rcc_release_reset(hwp_hpsys_rcc, gate / 32, 1u << (gate % 32));
    __DSB();
    __set_PRIMASK(mask);
}
