#include "components/lcdc/internal.h"
#include "components/clock/gate.h"
#include "components/driver/port.h"
#include "components/memory/regions.h"
#include "components/power/lock.h"

const sf_lcdc_controller_t sf_lcdc1 = {hwp_lcdc1};
static sf_driver_port_t port;
static void (*volatile irq_handler)(void);
sf_sem_t sf_lcdc_wakeup;

void LCDC1_IRQHandler(void)
{
    void (*handler)(void) = irq_handler;
    if (handler) {
        handler();
    }
}

void sf_lcdc_irq_enable(void (*handler)(void))
{
    irq_handler = handler;
    NVIC_ClearPendingIRQ(LCDC1_IRQn);
    NVIC_SetPriority(LCDC1_IRQn, 5);
    NVIC_EnableIRQ(LCDC1_IRQn);
}

void sf_lcdc_irq_disable(void)
{
    NVIC_DisableIRQ(LCDC1_IRQn);
    NVIC_ClearPendingIRQ(LCDC1_IRQn);
    irq_handler = NULL;
}

void sf_lcdc_reset(void)
{
    sf_clock_reset(SF_GATE_LCDC1);
    ll_lcdc_set_auto_gate(hwp_lcdc1, 1);
    ll_lcdc_set_target_lcd(hwp_lcdc1, LL_LCDC_TARGET_PANEL0);
    ll_lcdc_set_lcd_reset_pin(hwp_lcdc1, 0);
    ll_lcdc_layer_set_active(hwp_lcdc1, 1, 0);
    ll_lcdc_te_disable(hwp_lcdc1);
}

sf_err_t sf_lcdc_claim(const sf_lcdc_controller_t *controller)
{
    if (controller != &sf_lcdc1) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err = sf_driver_port_claim(&port, 1);
    if (err != SF_OK) {
        return err;
    }
    if (!sf_sem_init(&sf_lcdc_wakeup, 0, 1)) {
        sf_driver_port_release(&port);
        return SF_ERR_NO_MEM;
    }
    sf_clock_enable(SF_GATE_LCDC1);
    ll_rcc_set_lcdc_clock_source(hwp_hpsys_rcc, 0); /* SYSCLK */
    sf_lcdc_reset();
    sf_power_acquire();
    return SF_OK;
}

void sf_lcdc_release(void)
{
    sf_lcdc_irq_disable();
    sf_sem_deinit(&sf_lcdc_wakeup);
    sf_clock_reset(SF_GATE_LCDC1);
    sf_clock_disable(SF_GATE_LCDC1);
    sf_driver_port_unlock(&port);
    sf_driver_port_release(&port);
    sf_power_release();
}

sf_err_t sf_lcdc_lock(void)
{
    return __get_IPSR() ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&port, 0);
}

void sf_lcdc_unlock(void)
{
    sf_driver_port_unlock(&port);
}

bool sf_lcdc_valid_rgb565(const uint16_t *pixels, uint16_t width, uint16_t height, bool writable)
{
    /* Both canvas and layer positions are inclusive 13-bit coordinates. */
    return width && !(width & 1u) && width <= 8192 && height && height <= 8192 &&
           !((uintptr_t)pixels & 3u) &&
           sf_mem_master_accessible(SF_MEM_MASTER_LCDC, pixels, (size_t)width * height * 2,
                                    writable);
}

void sf_lcdc_layer_rgb565(const uint16_t *pixels, uint16_t width, uint16_t height)
{
    LCD_IF_TypeDef *regs = hwp_lcdc1;
    ll_lcdc_set_canvas_pos(regs, 0, 0, width - 1, height - 1);
    ll_lcdc_layer_set_position(regs, 0, 0, 0, width - 1, height - 1);
    /* SF32LB57 LAYER0_CONFIG.WIDTH counts bytes per source line. */
    ll_lcdc_layer_config(regs, 0, LL_LCDC_FORMAT_RGB565, 255, width * 2, 0);
    ll_lcdc_layer_set_alpha_sel(regs, 0, 1);
    ll_lcdc_layer_set_src(
        regs, 0,
        sf_mem_master_address(SF_MEM_MASTER_LCDC, pixels, (size_t)width * height * 2, false));
    ll_lcdc_layer_set_active(regs, 0, 1);
    __DSB();
}
