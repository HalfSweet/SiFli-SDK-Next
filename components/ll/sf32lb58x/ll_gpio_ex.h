/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __LL_GPIO_EX_H
#define __LL_GPIO_EX_H

#include <stdint.h>
#include "register.h"
#include "ll_gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ll_gpio_ex.h
 * @brief Header-only extended low-level GPIO APIs for SF32LB58x (PA00..PA93, 3 banks).
 */

/* GPIO1 banks are spaced by 0x80 bytes (DIR0 at +0x00, DIR1 at +0x80, DIR2 at +0x100). */
#define LL_GPIO_BANK_SIZE (0x80U)
#define LL_GPIO1_BANK0    ((ll_gpio_bank_t *)(GPIO1_BASE))
#define LL_GPIO1_BANK1    ((ll_gpio_bank_t *)(GPIO1_BASE + LL_GPIO_BANK_SIZE))
#define LL_GPIO1_BANK2    ((ll_gpio_bank_t *)(GPIO1_BASE + 2U * LL_GPIO_BANK_SIZE))

static inline ll_gpio_bank_t *ll_gpio_pa_resolve_bank(uint32_t pin, uint32_t *pin_mask)
{
    *pin_mask = 1UL << (pin & 31U);
    if (pin < 32U) {
        return LL_GPIO1_BANK0;
    }
    if (pin < 64U) {
        return LL_GPIO1_BANK1;
    }
    return LL_GPIO1_BANK2;
}

static inline void ll_gpio_pa_enable_output(uint32_t pin)
{
    ll_gpio_bank_t *bank;
    uint32_t pin_mask;

    bank = ll_gpio_pa_resolve_bank(pin, &pin_mask);
    ll_gpio_bank_enable_output(bank, pin_mask);
}

static inline void ll_gpio_pa_disable_output(uint32_t pin)
{
    ll_gpio_bank_t *bank;
    uint32_t pin_mask;

    bank = ll_gpio_pa_resolve_bank(pin, &pin_mask);
    ll_gpio_bank_disable_output(bank, pin_mask);
}

static inline void ll_gpio_pa_set_high(uint32_t pin)
{
    ll_gpio_bank_t *bank;
    uint32_t pin_mask;

    bank = ll_gpio_pa_resolve_bank(pin, &pin_mask);
    ll_gpio_bank_set_high(bank, pin_mask);
}

static inline void ll_gpio_pa_set_low(uint32_t pin)
{
    ll_gpio_bank_t *bank;
    uint32_t pin_mask;

    bank = ll_gpio_pa_resolve_bank(pin, &pin_mask);
    ll_gpio_bank_set_low(bank, pin_mask);
}

static inline void ll_gpio_pa_toggle(uint32_t pin)
{
    ll_gpio_bank_t *bank;
    uint32_t pin_mask;

    bank = ll_gpio_pa_resolve_bank(pin, &pin_mask);
    ll_gpio_bank_toggle(bank, pin_mask);
}

static inline uint32_t ll_gpio_pa_is_input_high(uint32_t pin)
{
    ll_gpio_bank_t *bank;
    uint32_t pin_mask;

    bank = ll_gpio_pa_resolve_bank(pin, &pin_mask);
    return ll_gpio_bank_is_input_high(bank, pin_mask);
}

static inline uint32_t ll_gpio_pa_is_output_high(uint32_t pin)
{
    ll_gpio_bank_t *bank;
    uint32_t pin_mask;

    bank = ll_gpio_pa_resolve_bank(pin, &pin_mask);
    return ll_gpio_bank_read_output_port(bank) & pin_mask;
}

static inline void ll_gpio_pa_enable_irq(uint32_t pin)
{
    ll_gpio_bank_t *bank;
    uint32_t pin_mask;

    bank = ll_gpio_pa_resolve_bank(pin, &pin_mask);
    ll_gpio_bank_enable_irq(bank, pin_mask);
}

static inline void ll_gpio_pa_disable_irq(uint32_t pin)
{
    ll_gpio_bank_t *bank;
    uint32_t pin_mask;

    bank = ll_gpio_pa_resolve_bank(pin, &pin_mask);
    ll_gpio_bank_disable_irq(bank, pin_mask);
}

static inline uint32_t ll_gpio_pa_is_irq_pending(uint32_t pin)
{
    ll_gpio_bank_t *bank;
    uint32_t pin_mask;

    bank = ll_gpio_pa_resolve_bank(pin, &pin_mask);
    return ll_gpio_bank_get_irq_pending(bank) & pin_mask;
}

static inline void ll_gpio_pa_clear_irq_pending(uint32_t pin)
{
    ll_gpio_bank_t *bank;
    uint32_t pin_mask;

    bank = ll_gpio_pa_resolve_bank(pin, &pin_mask);
    ll_gpio_bank_clear_irq_pending(bank, pin_mask);
}

static inline void ll_gpio_pa_config_irq_trigger(uint32_t pin, const ll_gpio_irq_config_t *cfg)
{
    ll_gpio_bank_t *bank;
    uint32_t pin_mask;

    bank = ll_gpio_pa_resolve_bank(pin, &pin_mask);
    ll_gpio_bank_config_irq_trigger(bank, pin_mask, cfg);
}

#ifdef __cplusplus
}
#endif

#endif /* __LL_GPIO_EX_H */
