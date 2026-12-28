/*
 * SPDX-FileCopyrightText: 2019-2026 SiFli Technologies(Nanjing) Co., Ltd
 * SPDX-License-Identifier: Apache-2.0
 *
 * SF32LB57 ROM controller handoff from bf0_lcpu_init.c, bf0_hal_patch.c,
 * bf0_hal_hpaon.c and bf0_hal_rcc.c in SiFli-SDK 32afb7f63.
 */
#include "controller.h"
#include "boot.h"
#include "calibration.h"
#include "components/clock/gate.h"
#include "components/hci/hci.h"
#include "components/power/lock.h"
#include "lcpu_config_type_int.h"
#include "queue.h"
#include "records.h"
#include "register.h"
#include <string.h>

#define PATCH_RAM  0x20410000u
#define PATCH_SIZE 0x3600u
#define ROM_CONFIG 0x20413800u

static volatile sf57_ring_t *const tx = (void *)0x2007fe00;
static volatile sf57_ring_t *const rx = (void *)0x20413a00;
static volatile sf57_boot_message_t *const msg = (void *)0x2007fc00;
static volatile bool running;
static sf_hci_rx_cb_t rx_callback;
static void *rx_context;

static bool wait_bits(volatile uint32_t *reg, uint32_t mask, uint32_t expected, uint32_t us)
{
    const uint32_t start = DWT->CYCCNT;
    do {
        if ((*reg & mask) == expected) {
            return true;
        }
    } while ((uint32_t)(DWT->CYCCNT - start) < us * SF57_CYCLES_US);
    return false;
}

static void delay_us(uint32_t us)
{
    const uint32_t start = DWT->CYCCNT;
    while ((uint32_t)(DWT->CYCCNT - start) < us * SF57_CYCLES_US) {
    }
}

/* HAL_RCC_Reset_and_Halt_LCPU(0). Needs the low-power domain held active. */
static bool halt_lcpu(void)
{
    SET_BIT(hwp_lpsys_aon->PMR, LPSYS_AON_PMR_CPUWAIT);
    const uint32_t reset = LPSYS_RCC_RSTR1_LCPU | LPSYS_RCC_RSTR1_MAC;
    hwp_lpsys_rcc->RSTR1 = reset;
    if (!wait_bits(&hwp_lpsys_rcc->RSTR1, reset, reset, 10000)) {
        return false;
    }
    if (hwp_lpsys_aon->SLP_CTRL & LPSYS_AON_SLP_CTRL_SLEEP_STATUS) {
        SET_BIT(hwp_lpsys_aon->SLP_CTRL, LPSYS_AON_SLP_CTRL_WKUP_REQ);
        if (!wait_bits(&hwp_lpsys_aon->SLP_CTRL, LPSYS_AON_SLP_CTRL_SLEEP_STATUS, 0, 10000)) {
            return false;
        }
    }
    CLEAR_BIT(hwp_lpsys_rcc->RSTR1, reset);
    return true;
}

static bool hold_lcpu(void)
{
    SET_BIT(hwp_hpsys_aon->ISSR, HPSYS_AON_ISSR_HP2LP_REQ);
    delay_us(230);
    const uint32_t active = HPSYS_AON_ISSR_LP_ACTIVE;
    if (!wait_bits(&hwp_hpsys_aon->ISSR, active, active, 10000)) {
        return false;
    }
    delay_us(30);
    if (!(hwp_hpsys_aon->ISSR & active) || !halt_lcpu()) {
        return false;
    }
    sf_clock_enable(SF_GATE_EFUSEC);
    sf_clock_enable(SF_GATE_MAILBOX1);
    hwp_lpsys_rcc->ESR1 = LPSYS_RCC_ESR1_MAILBOX2 | LPSYS_RCC_ESR1_PATCH | LPSYS_RCC_ESR1_MAC |
                          LPSYS_RCC_ESR1_PHY | LPSYS_RCC_ESR1_RFC | LPSYS_RCC_ESR1_DMAC2;
    SET_BIT(hwp_lpsys_aon->ACR, LPSYS_AON_ACR_HXT48_REQ);
    if (!wait_bits(&hwp_lpsys_aon->ACR, LPSYS_AON_ACR_HXT48_RDY, LPSYS_AON_ACR_HXT48_RDY, 10000)) {
        return false;
    }
    /* The CPU clock must stay at or below 24 MHz during loading. */
    MODIFY_REG(hwp_lpsys_rcc->CFGR,
               LPSYS_RCC_CFGR_HDIV1 | LPSYS_RCC_CFGR_PDIV1 | LPSYS_RCC_CFGR_PDIV2,
               2u | (1u << LPSYS_RCC_CFGR_PDIV1_Pos) | (5u << LPSYS_RCC_CFGR_PDIV2_Pos));
    MODIFY_REG(hwp_lpsys_rcc->CSR, LPSYS_RCC_CSR_SEL_PERI | LPSYS_RCC_CSR_SEL_SYS,
               LPSYS_RCC_CSR_SEL_PERI | 1u);
    hwp_lpsys_aon->SPR = 0;
    hwp_lpsys_aon->PCR = 0;
    return true;
}

static void configure_rom(void)
{
    /* Patch, volatile NVDS, ROM/RF configuration, RX and audio buffers.
     * The controller owns this window from CPUWAIT release until reset. */
    memset((void *)PATCH_RAM, 0, 0x4000);
    uint8_t *config = (void *)ROM_CONFIG;
    *(uint32_t *)config = LPCU_CONFIG_MAGIC_NUM;
    *(uint32_t *)(config + LCPU_CONFIG_WDT_TIME_ROM_OFFSET) = 10;
    *(uint32_t *)(config + LCPU_CONFIG_WDT_STATUS_ROM_OFFSET) = 0xff;
    *(uint16_t *)(config + LCPU_CONFIG_WDT_CLK_ROM_OFFSET) = 32768;
    /* The low-power clock is the internal RC. The LCPU calibrates it. */
    config[LCPU_CONFIG_IS_RCCAL_IN_L_ROM_OFFSET] = 1;
    *(uint32_t *)(config + LCPU_CONFIG_BT_ROM_CONFIG_ROM_OFFSET) = 1u << 6;
    *tx = (sf57_ring_t){.reader = 0x2a07fe14, .writer = 0x2007fe14, .capacity = sizeof(tx->data)};
    hwp_mailbox1->C1ICR = 1;
    hwp_mailbox2->C1ICR = 1;
    SET_BIT(hwp_mailbox1->C1IER, 1);
}

static bool install_patch(const uint8_t *image, size_t size)
{
    const uint32_t count = (sizeof(patch_records) - 8) / 8;
    if (patch_records[0] != 0x50544348 || patch_records[1] != count * 8 || count > 31) {
        return false;
    }
    memcpy((void *)PATCH_RAM, image, size);
    hwp_patch->CER = 0;
    for (uint32_t i = 0; i < count; ++i) {
        *(volatile uint32_t *)(PATCH_BASE + 4 * i) = patch_records[2 + 2 * i] & PATCH_CH0_ADDR;
        hwp_patch->CSR = 1u << i;
        hwp_patch->CDR = patch_records[3 + 2 * i];
    }
    hwp_patch->CSR = 0;
    uint32_t mask = (1u << count) - 1;
    hwp_patch->CER = mask;
    return hwp_patch->CER == mask;
}

const char *sf57_controller_start(const uint8_t *image, size_t size, sf57_controller_boot_t *report)
{
    if (!image || !report || size < 12 || size > PATCH_SIZE || (size & 3)) {
        return "image size";
    }
    uint32_t header[3];
    memcpy(header, image, sizeof(header));
    if (header[0] != 0x48434150 || header[1] != 11 || !(header[2] & 1) ||
        header[2] != PATCH_RAM + 0x1001 || header[2] >= PATCH_RAM + size) {
        return "image header";
    }
    report->host_id = SCB->CPUID;
    if (report->host_id != 0x410fd214 || hwp_hpsys_cfg->IDR != 0xc2051c01) {
        return "silicon revision";
    }
    /* Its link timing assumes a constant HCLK. Never detached. */
    static sf_clock_client_t clock = {.prepare = sf_clock_refuse};
    static bool attached;
    if (!attached && sf_clock_attach(&clock) != SF_OK) {
        return "task context";
    }
    attached = true;
    /* The LCPU reads the HCI ring in HPSYS SRAM until reset. Never released. */
    sf_power_acquire();
    SET_BIT(CoreDebug->DEMCR, CoreDebug_DEMCR_TRCENA_Msk);
    SET_BIT(DWT->CTRL, DWT_CTRL_CYCCNTENA_Msk);
    uint32_t before = DWT->CYCCNT;
    for (int i = 0; i < 16; ++i) {
        __NOP();
    }
    if (DWT->CYCCNT == before || !hold_lcpu()) {
        return "wake/reset";
    }
    configure_rom();
    if (!install_patch(image, size)) {
        return "patch";
    }
    if (!sf57_rf_calibrate()) {
        return "RF calibration";
    }
    report->challenge = DWT->CYCCNT;
    *msg = (sf57_boot_message_t){.challenge = report->challenge};
    __DMB();
    msg->request = SF57_BOOT_REQUEST;
    __DSB();
    /* Keep the active request asserted while the host owns the radio. */
    CLEAR_BIT(hwp_lpsys_aon->PMR, LPSYS_AON_PMR_CPUWAIT);
    if (!wait_bits(&msg->completed, UINT32_MAX, SF57_BOOT_DONE, 500000)) {
        return "LCPU startup timeout";
    }
    __DMB();
    report->controller_id = msg->cpuid;
    report->response = msg->response;
    report->vtor = msg->vtor;
    if (report->controller_id != 0x410fd215 || report->vtor ||
        report->response != sf57_reply(report->challenge)) {
        return "LCPU boot reply";
    }
    if (!wait_bits(&rx->capacity, UINT32_MAX, sizeof(rx->data), 500000) ||
        rx->reader != 0x20413a14 || rx->writer != 0x20413a14) {
        return "HCI RX queue";
    }
    running = true;
    return NULL;
}

bool sf_hci_write(const uint8_t *packet, size_t size)
{
    if (!running || !sf57_publish(tx, packet, size)) {
        return false;
    }
    __DSB();
    hwp_mailbox1->C1ITR = 1;
    return true;
}

int sf_hci_read(uint8_t *out, size_t capacity)
{
    if (!running) {
        return -1;
    }
    /* Clear before reading, so a later publication raises the line again. Read
     * the ring even if its notification was coalesced or already consumed. */
    hwp_mailbox2->C1ICR = 1;
    __DSB();
    return sf57_receive(rx, out, capacity);
}

/* Channel 0 of the LCPU to HCPU mailbox. See HAL_MAILBOX_IRQHandler. */
void LCPU2HCPU_IRQHandler(void)
{
    const uint32_t status = hwp_mailbox2->C1MISR;
    hwp_mailbox2->C1ICR = status;
    __DSB();
    if (status & 1u) {
        rx_callback(rx_context);
    }
}

void sf_hci_set_rx_callback(sf_hci_rx_cb_t callback, void *context)
{
    NVIC_DisableIRQ(LCPU2HCPU_IRQn);
    if (!callback || !running) {
        return;
    }
    rx_callback = callback;
    rx_context = context;
    /* The ROM unmasks its own sending channel. Setting the bit again is the
     * receiver side of ipc_hw_enable_interrupt2(). */
    SET_BIT(hwp_mailbox2->C1IER, 1);
    NVIC_SetPriority(LCPU2HCPU_IRQn, 5);
    NVIC_EnableIRQ(LCPU2HCPU_IRQn);
}

void sf_hci_stop(void)
{
    if (running) {
        running = false;
        NVIC_DisableIRQ(LCPU2HCPU_IRQn);
        (void)halt_lcpu();
    }
}
