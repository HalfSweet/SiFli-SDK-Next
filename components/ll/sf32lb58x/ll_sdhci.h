/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __LL_SDHCI_H
#define __LL_SDHCI_H

#include <stdint.h>
#include "register.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ll_sdhci.h
 * @brief Header-only low-level SDHCI 3.0 register helpers for SF32LB58x SDMMC1/2
 *        (pass SDHCI1_BASE or SDHCI2_BASE with register offsets from regs/sdhci.h).
 */

static inline uint32_t ll_sdhci_read32(uintptr_t base, uint32_t offset)
{
    return *(volatile uint32_t *)(base + offset);
}

static inline uint16_t ll_sdhci_read16(uintptr_t base, uint32_t offset)
{
    return *(volatile uint16_t *)(base + offset);
}

static inline uint8_t ll_sdhci_read8(uintptr_t base, uint32_t offset)
{
    return *(volatile uint8_t *)(base + offset);
}

static inline void ll_sdhci_write32(uintptr_t base, uint32_t offset, uint32_t val)
{
    *(volatile uint32_t *)(base + offset) = val;
}

static inline void ll_sdhci_write16(uintptr_t base, uint32_t offset, uint16_t val)
{
    *(volatile uint16_t *)(base + offset) = val;
}

static inline void ll_sdhci_write8(uintptr_t base, uint32_t offset, uint8_t val)
{
    *(volatile uint8_t *)(base + offset) = val;
}

#ifdef __cplusplus
}
#endif

#endif /* __LL_SDHCI_H */
