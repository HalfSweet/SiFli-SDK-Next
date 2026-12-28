/* SF32LB52 and SF32LB57 NOR, non-secure-boot development boards only.
 * ROM has already enabled HXT48 and mapped the NOR to load this image into SRAM.
 * Keep that mapping. Boot only a complete XIP image described by our tables. */
#include "ptab.h"
#include "components/clock/nor.h"
#include "components/bootloader/image.h"
#include "components/cmsis/cm33.h"
#include "components/ftab/ftab.h"
#include "components/uart/uart.h"
#ifdef SF32LB52X
#include "ll_hpsys_aon.h"
#include "ll_rcc.h"
#endif
#ifdef SF_APP_B_BASE
#include "components/flash/port.h"
#include "components/ota/record.h"
#endif

static _Noreturn void reject(void)
{
    sf_uart_hw_write_string(&sf_uart_hw1, "BL2 INVALID APP\n");
    for (;;) {
        __WFI();
    }
}

#ifdef SF32LB52X
/* The SF32LB52 ROM runs the CPU from HRC48 without calibration, at about half of
 * its nominal rate. The crystal already clocks USART1. Applications expect the
 * exact 48 MHz of HXT48. */
static bool select_crystal(void)
{
    ll_aon_hxt48_req_set(hwp_hpsys_aon, LL_AON_PM_ACTIVE);
    for (uint32_t n = 48000; !ll_aon_hxt48_is_ready(hwp_hpsys_aon); --n) {
        if (!n) {
            return false;
        }
    }
    ll_rcc_set_sys_clock_source(hwp_hpsys_rcc, LL_RCC_SYS_CLKSRC_HXT48);
    __DSB();
    return ll_rcc_get_sys_clock_source(hwp_hpsys_rcc) == LL_RCC_SYS_CLKSRC_HXT48;
}
#endif

/* BL2 does not enable the D-cache, so each load can be a separate NOR access.
 * Volatile words keep the compiler from using the bytewise memcpy of Picolibc. */
static bool read_mapped(void *context, uint32_t offset, void *data, uint32_t size)
{
    const volatile uint32_t *in = (const volatile uint32_t *)((uintptr_t)context + offset);
    uint32_t *out = data;
    for (uint32_t i = 0; i < size / 4; ++i) {
        out[i] = in[i];
    }
    return true;
}

/* Check the image that the CPU sees at its link address. */
static bool check_app(uint32_t *reset)
{
    static const sf_image_slot_t slot = {SF_APP_BASE, SF_APP_CAPACITY, SF_APP_STACK};
    return sf_image_check(&slot, read_mapped, (void *)(uintptr_t)SF_APP_BASE, reset);
}

#ifdef SF_APP_B_BASE
/* The records lie outside both slots, where the address alias has no effect. */
static const sf_ota_record_t *stored(uint32_t sector)
{
    return (const sf_ota_record_t *)(uintptr_t)(SF_OTADATA_BASE + sector * 4096u);
}

static bool mark_tried(uint32_t sector)
{
    const uint32_t done = 0;
    const volatile uint32_t *word = &stored(sector)->tried;
    sf_flash_port_program((uint32_t)(uintptr_t)word - SF_NOR_BASE, &done, sizeof(done));
    return *word == done;
}

/* Start the selected slot, or the other one when its image is not intact. */
static uint32_t select_app(void)
{
    const sf_ota_record_t records[2] = {*stored(0), *stored(1)};
    const sf_ota_choice_t choice = sf_ota_choose(records);
    for (uint32_t i = 0; i < 2; ++i) {
        /* Map before the check, so that exactly the checked bytes execute. This
         * also replaces a mapping that a warm reset could preserve. */
        sf_flash_port_map(SF_APP_BASE - SF_NOR_BASE, SF_APP_CAPACITY,
                          choice.slot ^ i ? SF_APP_B_BASE - SF_APP_BASE : 0);
        uint32_t reset;
        const bool intact = check_app(&reset);
        /* An update gets one attempt. Record it before the image can run. */
        if (choice.trial && !i && !mark_tried((uint32_t)choice.newest)) {
            continue;
        }
        if (intact) {
            return reset;
        }
    }
    reject();
}
#else
static uint32_t select_app(void)
{
    uint32_t reset;
    if (!check_app(&reset)) {
        reject();
    }
    return reset;
}
#endif

_Noreturn void sf_entry(void)
{
    sf_uart_hw_write_string(&sf_uart_hw1,
                            "SiFli SDK Next | BL2 | ptab v3 | SRAM " SF_BL_ADDRESS "\n");
    sf_ftab_info_t app;
    if (!sf_ftab_read_image((const void *)(uintptr_t)SF_TABLE_BASE, SF_TABLE_CAPACITY,
                            SF_TABLE_BASE, SF_FTAB_HCPU, &app) ||
        app.base != SF_APP_BASE || app.capacity != SF_APP_CAPACITY ||
        app.exec_base != SF_APP_BASE) {
        reject();
    }
#ifdef SF32LB52X
    if (!select_crystal()) {
        reject();
    }
#endif
    /* The faster clock also shortens the image check. */
    if (!sf_clock_nor_start()) {
        reject();
    }
    const uint32_t reset = select_app();
    /* Application startup may overwrite BL2 code, data and stack. Drop the
     * boot stack limit before switching MSP. Reset_Handler installs its own
     * limits and must never return to this image. */
    typedef void (*reset_fn_t)(void) __NO_RETURN;
    __disable_irq();
    __set_MSPLIM(0);
    __DSB();
    __ISB();
    __set_MSP(SF_APP_STACK);
    ((reset_fn_t)reset)();
}
