#include "components/clock/nor.h"
#include "components/clock/chip.h"
#include "components/cmsis/cm33.h"
#include "components/nor/controller.h"
#include "ll_hpsys_aon.h"
#include "ll_hpsys_cfg.h"
#include "ll_mpi.h"

/* DLL2 supplies 288 MHz independently of HCLK. The dividers follow bsp_init.c of
 * the boards in SiFli-SDK: 96 MHz on MPI2 of SF32LB57 and 72 MHz elsewhere. */
enum { SOURCE_HZ = 288000000 };
#if SF_NOR_MPI == 3
enum { DIVIDER = 4 };
#define GET_SOURCE ll_rcc_get_mpi3_clock_source
#define SET_SOURCE ll_rcc_set_mpi3_clock_source
#else
#ifdef SF32LB52X
enum { DIVIDER = 4 };
#else
enum { DIVIDER = 3 };
#endif
#define GET_SOURCE ll_rcc_get_mpi2_clock_source
#define SET_SOURCE ll_rcc_set_mpi2_clock_source
#endif

bool sf_clock_nor_ready(void)
{
    HPSYS_RCC_TypeDef *rcc = hwp_hpsys_rcc;
    return GET_SOURCE(rcc) == LL_RCC_MPI_CLKSRC_DLL2 &&
           ll_rcc_dll_is_ready(rcc, LL_RCC_DLL_INDEX_2) &&
           ll_rcc_dll_get_stg(rcc, LL_RCC_DLL_INDEX_2) == LL_RCC_DLL_STG_288M &&
           (SF_NOR->PSCLR & MPI_PSCLR_DIV) == DIVIDER;
}

bool sf_clock_nor_start(void)
{
    HPSYS_RCC_TypeDef *rcc = hwp_hpsys_rcc;
    if (ll_rcc_get_sys_clock_source(rcc) != LL_RCC_SYS_CLKSRC_HXT48 || GET_SOURCE(rcc) != 0 ||
        !ll_aon_hxt48_is_ready(hwp_hpsys_aon) ||
        (hwp_hpsys_cfg->SYSCR & HPSYS_CFG_SYSCR_LDO_VSEL) ||
        !sf_clock_start_dll(LL_RCC_DLL_INDEX_2, SOURCE_HZ)) {
        return false;
    }
    __DSB();
    for (unsigned n = SF_CLOCK_POLLS; ll_mpi_is_busy(SF_NOR); --n) {
        if (!n) {
            return false;
        }
    }
    ll_mpi_set_clock_div(SF_NOR, DIVIDER);
    __DSB();
    SET_SOURCE(rcc, LL_RCC_MPI_CLKSRC_DLL2);
    __DSB();
    __ISB();
    return sf_clock_nor_ready();
}
