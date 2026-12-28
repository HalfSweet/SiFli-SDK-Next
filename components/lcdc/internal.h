#ifndef SF_LCDC_INTERNAL_H
#define SF_LCDC_INTERNAL_H

#include "components/lcdc/lcdc.h"
#include "components/clock/clock.h"
#include "components/cmsis/cm33.h"
#include "components/runtime/semaphore.h"
#include "ll_lcdc.h"
#include "ll_rcc.h"
#include <stdbool.h>

struct sf_lcdc_controller {
    LCD_IF_TypeDef *regs;
};

sf_err_t sf_lcdc_claim(const sf_lcdc_controller_t *controller);
void sf_lcdc_release(void);
sf_err_t sf_lcdc_lock(void);
void sf_lcdc_unlock(void);
void sf_lcdc_reset(void);
/* LCDC1 has a single owner. Bind the active mode's handler with IRQs masked. */
void sf_lcdc_irq_enable(void (*handler)(void));
void sf_lcdc_irq_disable(void);
/* Given once per armed interrupt to wake the waiting task. It never carries a
 * result. Drain it in task context before arming the next one. */
extern sf_sem_t sf_lcdc_wakeup;
bool sf_lcdc_valid_rgb565(const uint16_t *pixels, uint16_t width, uint16_t height, bool writable);
void sf_lcdc_layer_rgb565(const uint16_t *pixels, uint16_t width, uint16_t height);

#endif
