#ifndef TEST_SF32LB57_LCD_LL_GPIO_EX_H
#define TEST_SF32LB57_LCD_LL_GPIO_EX_H

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

typedef struct {
    uint32_t enabled, high, irq, mode;
    bool clock;
} ll_gpio_bank_t;

extern ll_gpio_bank_t fake_gpio;

static inline ll_gpio_bank_t *ll_gpio_pa_resolve_bank(unsigned line, uint32_t *bit)
{
    if (!fake_gpio.clock || (line != 29 && line != 30)) {
        abort();
    }
    *bit = 1u << line;
    return &fake_gpio;
}

static inline bool ll_gpio_bank_is_output_enabled(ll_gpio_bank_t *bank, uint32_t bit)
{
    return bank->enabled & bit;
}

static inline bool ll_gpio_bank_is_irq_enabled(ll_gpio_bank_t *bank, uint32_t bit)
{
    return bank->irq & bit;
}

static inline uint32_t ll_gpio_bank_get_output_mode(ll_gpio_bank_t *bank)
{
    return bank->mode;
}

static inline bool ll_gpio_pa_is_output_high(unsigned line)
{
    return fake_gpio.high & (1u << line);
}

static inline void ll_gpio_pa_set_high(unsigned line)
{
    fake_gpio.high |= 1u << line;
}

static inline void ll_gpio_pa_set_low(unsigned line)
{
    fake_gpio.high &= ~(1u << line);
}

/* Connecting or disconnecting an active-low chip select must never assert it. */
static inline void ll_gpio_pa_enable_output(unsigned line)
{
    if (!ll_gpio_pa_is_output_high(line)) {
        abort();
    }
    fake_gpio.enabled |= 1u << line;
}

static inline void ll_gpio_pa_disable_output(unsigned line)
{
    if (!ll_gpio_pa_is_output_high(line)) {
        abort();
    }
    fake_gpio.enabled &= ~(1u << line);
}

#endif
