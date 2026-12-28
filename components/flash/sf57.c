/*
 * SPDX-FileCopyrightText: 2019-2026 SiFli Technologies(Nanjing) Co., Ltd
 * SPDX-License-Identifier: Apache-2.0
 *
 * NOR commands from drivers/hal/bf0_hal_mpi.c, bf0_hal_mpi_ex.c and
 * flash_table.c in SiFli-SDK. The ROM configures single-line FREAD for XIP.
 * Manual commands leave that configuration, the clock and the pins alone.
 */
#include "components/flash/port.h"
#include "components/cmsis/cm33.h"
#include "components/nor/controller.h"

/* The NOR cannot serve instruction, literal or vector fetches while a command
 * runs. Everything between enter() and leave() is inlined into functions that
 * startup copies to SRAM with .data. They call nothing. PRIMASK does not mask
 * the NMI, which the LCPU can raise if HPSYS_CFG DBGR.LP2HP_NMIE is set. No SDK
 * component sets it. */
#define RAM_CODE   __attribute__((section(".ramfunc"), noinline))
#define RAM_INLINE __attribute__((always_inline)) static inline

enum {
    WREN = 0x06,
    RDSR = 0x05,
    PP = 0x02,
    SE = 0x20,
    FREAD = 0x0b,
    WIP = 1,
};

#define COMMAND       (1u << MPI_CCR1_IMODE_Pos)
#define ADDRESS       ((1u << MPI_CCR1_ADMODE_Pos) | (2u << MPI_CCR1_ADSIZE_Pos))
#define DATA_IN       (1u << MPI_CCR1_DMODE_Pos)
#define DATA_OUT      (DATA_IN | (1u << MPI_CCR1_FMODE_Pos))
#define DUMMY(cycles) ((uint32_t)(cycles) << MPI_CCR1_DCYC_Pos)

/* One 64-byte transfer takes 23 us at 24 MHz. A status read takes at least
 * 16 serial clocks, so the longer limit exceeds 1.3 s at 96 MHz. */
#define TRANSFER_POLLS (1u << 20)
#define BUSY_POLLS     (1u << 23)

/* The code to return to is in the NOR, so a hung command can only reset. */
RAM_INLINE __NO_RETURN void restart(void)
{
    __DSB();
    SCB->AIRCR = (0x5fau << SCB_AIRCR_VECTKEY_Pos) | (SCB->AIRCR & SCB_AIRCR_PRIGROUP_Msk) |
                 SCB_AIRCR_SYSRESETREQ_Msk;
    __DSB();
    for (;;) {
        __NOP();
    }
}

typedef struct {
    uint32_t primask, displacement;
} saved_t;

RAM_INLINE saved_t enter(void)
{
    saved_t saved = {.primask = __get_PRIMASK()};
    __disable_irq();
    __DSB();
    __ISB();
    /* Keep AR1 physical whether or not aliasing applies to manual commands. */
    saved.displacement = SF_NOR->AAOAR;
    SF_NOR->AAOAR = 0;
    return saved;
}

RAM_INLINE void leave(saved_t saved)
{
    SF_NOR->AAOAR = saved.displacement;
    __DSB();
    __ISB();
    __set_PRIMASK(saved.primask);
}

RAM_INLINE void issue(uint32_t config, uint32_t command, uint32_t address)
{
    SF_NOR->CCR1 = config;
    SF_NOR->AR1 = address;
    SF_NOR->CMDR1 = command;
    for (uint32_t n = TRANSFER_POLLS; !(SF_NOR->SR & MPI_SR_TCF); --n) {
        if (!n) {
            restart();
        }
    }
    SF_NOR->SCR |= MPI_SCR_TCFC;
}

RAM_INLINE void wait_idle(void)
{
    for (uint32_t n = BUSY_POLLS;; --n) {
        SF_NOR->DLR1 = 0; /* One byte. */
        issue(COMMAND | DATA_IN, RDSR, 0);
        if (!(SF_NOR->DR & WIP)) {
            return;
        }
        if (!n) {
            restart();
        }
    }
}

RAM_CODE void sf_flash_port_read(uint32_t address, uint32_t *words, uint32_t size)
{
    saved_t saved = enter();
    SF_NOR->DLR1 = size - 1;
    issue(COMMAND | ADDRESS | DUMMY(8) | DATA_IN, FREAD, address);
    for (uint32_t i = 0; i < size / 4; ++i) {
        words[i] = SF_NOR->DR;
    }
    leave(saved);
}

RAM_CODE void sf_flash_port_program(uint32_t address, const uint32_t *words, uint32_t size)
{
    saved_t saved = enter();
    issue(COMMAND, WREN, 0);
    for (uint32_t i = 0; i < size / 4; ++i) {
        SF_NOR->DR = words[i];
    }
    SF_NOR->DLR1 = size - 1;
    issue(COMMAND | ADDRESS | DATA_OUT, PP, address);
    wait_idle();
    leave(saved);
}

RAM_CODE void sf_flash_port_erase(uint32_t address)
{
    saved_t saved = enter();
    issue(COMMAND, WREN, 0);
    issue(COMMAND | ADDRESS, SE, address);
    wait_idle();
    leave(saved);
}

void sf_flash_port_invalidate(uint32_t cpu_address, uint32_t size)
{
    void *start = (void *)(uintptr_t)cpu_address;
    SCB_InvalidateDCache_by_Addr(start, (int32_t)size);
    SCB_InvalidateICache_by_Addr(start, (int32_t)size);
}

uint32_t sf_flash_port_displacement(void)
{
    return SF_NOR->AAOAR;
}

void sf_flash_port_map(uint32_t address, uint32_t size, uint32_t displacement)
{
    SF_NOR->AAOAR = 0;
    SF_NOR->AASAR = address & MPI_AASAR_SA;
    SF_NOR->AAEAR = (address + size + 0x3ff) & MPI_AAEAR_EA;
    SF_NOR->AAOAR = displacement & MPI_AAOAR_OA;
    __DSB();
    __ISB();
    /* Lines read through the old mapping describe the other slot. */
    if (SCB->CCR & SCB_CCR_DC_Msk) {
        SCB_CleanInvalidateDCache();
    }
    if (SCB->CCR & SCB_CCR_IC_Msk) {
        SCB_InvalidateICache();
    }
}
