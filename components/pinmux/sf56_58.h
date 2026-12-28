#ifndef SF_PINMUX_SF56_58_H
#define SF_PINMUX_SF56_58_H

#include "components/pinmux/pad.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* SiFli-SDK 32afb7f63, drivers/cmsis/sf32lb{56,58}x/register.h, {hp,lp}sys_{rcc,pinmux}.h,
 * and rtc.h. Both families have ENR1 clock gates and separate HP and LP pad arrays. */
typedef struct {
    unsigned sip_bank_size;
    sf_pad_t wake_pa;
    sf_pad_t wake_pb;
    unsigned wake_count;
    uintptr_t rtc_pawkup;
} pin_layout_t;

/* Protect shared ENR1, PINR and RTC fields against interrupts on this core. */
static inline uint32_t pin_lock(void)
{
    uint32_t mask;
    __asm__ volatile("mrs %0, primask\ncpsid i" : "=r"(mask) : : "memory");
    return mask;
}

static inline void pin_unlock(uint32_t mask)
{
    __asm__ volatile("msr primask, %0" : : "r"(mask) : "memory");
}

static inline bool pin_lpsys(sf_pad_t pad)
{
    return (pad >= SF_PB00 && pad < SF_SA00) || pad >= SF_SC00;
}

/* The public pad IDs are stable across chips. PINMUX1 orders SA, SB, PA and PINMUX2
 * orders SC, PB. The caller has already checked the pad against the selected part. */
static inline volatile uint32_t *pin_reg(const pin_layout_t *layout, sf_pad_t pad)
{
    bool lp = pin_lpsys(pad);
    uintptr_t base = lp ? 0x50003000u : 0x40003000u;
    volatile uint32_t *enr1 = (volatile uint32_t *)(lp ? 0x50000008u : 0x40000008u);
    *enr1 |= lp ? 1u << 3 : 1u << 2;
    (void)*enr1;

    unsigned index;
    if (lp) {
        index = pad >= SF_SC00 ? pad - SF_SC00 : 6u + pad - SF_PB00;
    } else if (pad >= SF_SB00) {
        index = layout->sip_bank_size + pad - SF_SB00;
    } else if (pad >= SF_SA00) {
        index = pad - SF_SA00;
    } else {
        index = 2u * layout->sip_bank_size + pad - SF_PA00;
    }
    return (volatile uint32_t *)(base + index * sizeof(uint32_t));
}

typedef struct {
    volatile uint32_t *reg;
    uint32_t pe;
} pin_wake_t;

/* HAL_PIN_SetAonPE in drivers/hal/bf0_hal_pinmux.c. PAWKUP and PBWKUP are consecutive.
 * Each wake pad has an enable bit and a pull direction bit eight positions above it. */
static inline pin_wake_t pin_wake(const pin_layout_t *layout, sf_pad_t pad)
{
    bool lp = pin_lpsys(pad);
    unsigned index = pad - (lp ? layout->wake_pb : layout->wake_pa);
    uintptr_t reg = layout->rtc_pawkup + (lp ? sizeof(uint32_t) : 0u);
    return (pin_wake_t){
        .reg = (volatile uint32_t *)reg,
        .pe = index < layout->wake_count ? 1u << index : 0u,
    };
}

static inline void pin_write_wake(pin_wake_t wake, uint32_t value)
{
    if (wake.pe) {
        uint32_t mask = wake.pe | (wake.pe << 8);
        *wake.reg = (*wake.reg & ~mask) | (value & mask);
    }
}

static inline void pin_apply(const pin_layout_t *layout, sf_pad_t pad, const sf_pin_route_t *route,
                             const sf_pin_config_t *cfg, uint32_t fsel_mask, bool mode_pad)
{
    volatile uint32_t *reg = pin_reg(layout, pad);
    uint32_t value = pin_update(*reg, route, cfg, fsel_mask, 4, mode_pad);
    if (cfg->pull != SF_PULL_KEEP) {
        bool up = cfg->pull == SF_PULL_UP;
        bool enable = up || cfg->pull == SF_PULL_DOWN;
        pin_wake_t wake = pin_wake(layout, pad);
        pin_write_wake(wake, (enable ? wake.pe : 0u) | (up ? wake.pe << 8 : 0u));
    }
    *reg = value;
}

static inline sf_err_t pin_save(const pin_layout_t *layout, sf_pad_t pad, sf_pin_state_t *out)
{
    pin_wake_t wake = pin_wake(layout, pad);
    uint32_t irq = pin_lock();
    out->value = *pin_reg(layout, pad);
    out->wake = wake.pe ? *wake.reg & (wake.pe | (wake.pe << 8)) : 0u;
    pin_unlock(irq);
    return SF_OK;
}

/* Call with interrupts masked. The snapshot covers one pad, leaving shared routes intact. */
static inline void pin_restore(const pin_layout_t *layout, sf_pad_t pad,
                               const sf_pin_state_t *saved)
{
    volatile uint32_t *reg = pin_reg(layout, pad);
    pin_write_wake(pin_wake(layout, pad), saved->wake);
    *reg = saved->value;
}

#endif
