#include "components/sdcard/internal.h"
#include "components/cmsis/cm33.h"
#include <string.h>

static struct sf_sdcard first;
const sf_sdmmc_controller_t sf_sdmmc1 = {hwp_sdmmc1, SF_GATE_SDMMC1, SDMMC1_IRQn, &first};
#ifdef hwp_sdmmc2
static struct sf_sdcard second;
const sf_sdmmc_controller_t sf_sdmmc2 = {hwp_sdmmc2, SF_GATE_SDMMC2, SDMMC2_IRQn, &second};
#endif

bool sf_sdmmc_valid(const sf_sdmmc_controller_t *controller)
{
#ifdef hwp_sdmmc2
    if (controller == &sf_sdmmc2) {
        return true;
    }
#endif
    return controller == &sf_sdmmc1;
}

bool sf_sdmmc_valid_card(sf_sdcard_handle_t card)
{
#ifdef hwp_sdmmc2
    if (card == &second) {
        return true;
    }
#endif
    return card == &first;
}

enum {
    COMMAND_EVENTS = SD_SR_CMD_DONE | SD_SR_CMD_SENT | SD_SR_CMD_RSP_CRC | SD_SR_CMD_TIMEOUT,
    DATA_ERRORS = SD_SR_DATA_CRC | SD_SR_STARTBIT_ERROR | SD_SR_FIFO_UNDERRUN | SD_SR_FIFO_OVERRUN,
    DATA_EVENTS = DATA_ERRORS | SD_SR_DATA_DONE | SD_SR_DATA_TIMEOUT,
};

/* The task owns the status flags. Mask the line and wake it. */
void SDMMC1_IRQHandler(void)
{
    NVIC_DisableIRQ(SDMMC1_IRQn);
    sf_sem_give(&first.data_ready);
}

#ifdef hwp_sdmmc2
void SDMMC2_IRQHandler(void)
{
    NVIC_DisableIRQ(SDMMC2_IRQn);
    sf_sem_give(&second.data_ready);
}
#endif

/* Sleep through the card's access time. The caller still polls the status, so
 * the interrupt carries no result. The card timeout ends the wait in 500 ms. */
static void sleep_until_data(sf_sdcard_handle_t card)
{
    if (!sf_sem_can_block()) {
        return;
    }
    const sf_sdmmc_controller_t *controller = card->controller;
    (void)sf_sem_take(&card->data_ready, 0);
    NVIC_ClearPendingIRQ(controller->irq);
    NVIC_SetPriority(controller->irq, 5);
    ll_sdmmc_enable_irq(controller->regs, DATA_EVENTS | SD_SR_CARD_REMOVE);
    NVIC_EnableIRQ(controller->irq);
    /* An event that latched before its source was unmasked needs no sleep. */
    if (!(ll_sdmmc_get_status(controller->regs) & (DATA_EVENTS | SD_SR_CARD_REMOVE))) {
        (void)sf_sem_take(&card->data_ready, 600);
    }
    NVIC_DisableIRQ(controller->irq);
    ll_sdmmc_disable_irq(controller->regs, DATA_EVENTS | SD_SR_CARD_REMOVE);
    NVIC_ClearPendingIRQ(controller->irq);
}

uint32_t sf_sdmmc_speed(sf_sdcard_handle_t card, uint32_t hz)
{
    SD_TypeDef *regs = card->controller->regs;
    const uint32_t hclk = sf_clock_get_hz(SF_CLOCK_HCLK);
    uint32_t divider = 1u + (hclk - 1u) / hz;
    card->wanted_hz = hz;
    card->divider = divider < 2 ? 2 : divider;
    ll_sdmmc_stop_clock(regs);
    ll_sdmmc_set_clock_div(regs, card->divider - 1);
    ll_sdmmc_start_clock(regs);
    uint32_t actual = hclk / card->divider;
    ll_sdmmc_set_timeout(regs, actual / 2);
    return actual;
}

void sf_sdmmc_run(sf_sdcard_handle_t card, bool on)
{
    if (on) {
        ll_sdmmc_start_clock(card->controller->regs);
    } else {
        ll_sdmmc_stop_clock(card->controller->regs);
    }
}

sf_err_t sf_sdmmc_start(const sf_sdmmc_controller_t *controller)
{
    sf_sdcard_handle_t card = controller->card;
    SD_TypeDef *regs = controller->regs;
    if (!sf_sem_init(&card->data_ready, 0, 1)) {
        return SF_ERR_NO_MEM;
    }
    card->controller = controller;
    sf_clock_enable(controller->gate);
    sf_clock_reset(controller->gate);
    WRITE_REG(regs->CDR, 0);
    WRITE_REG(regs->CLKCR, SD_CLKCR_STOP_CLK | SD_CLKCR_VOID_FIFO_ERROR);
    WRITE_REG(regs->PCR, SD_PCR_PWR);
    sf_sdmmc_speed(card, 400000);
    return SF_OK;
}

void sf_sdmmc_stop(sf_sdcard_handle_t card)
{
    SD_TypeDef *regs = card->controller->regs;
    ll_sdmmc_stop_clock(regs);
    ll_sdmmc_power_off(regs);
    sf_clock_reset(card->controller->gate);
    sf_clock_disable(card->controller->gate);
    sf_sem_deinit(&card->data_ready);
    card->controller = NULL;
}

sf_err_t sf_sdmmc_command(sf_sdcard_handle_t card, unsigned index, uint32_t arg,
                          sf_sd_response_t type, uint32_t *response)
{
    SD_TypeDef *regs = card->controller->regs;
    /* Leave at least eight bus clocks between commands. */
    for (uint32_t n = card->divider * 8; n; --n) {
        __NOP();
    }
    ll_sdmmc_clear_status(regs, COMMAND_EVENTS);
    ll_sdmmc_set_cmd_arg(regs, arg);
    uint32_t flags = SD_CCR_CMD_TX_EN | SD_CCR_CMD_START;
    if (type != SD_NONE) {
        flags |= SD_CCR_CMD_HAS_RSP;
    }
    if (type == SD_R2) {
        flags |= SD_CCR_CMD_LONG_RSP;
    }
    WRITE_REG(regs->CCR, (index << SD_CCR_CMD_INDEX_Pos) | flags);
    for (uint32_t polls = SF_CLOCK_HCLK_MAX_HZ / 1000; polls; --polls) {
        uint32_t status = ll_sdmmc_get_status(regs);
        if (status & SD_SR_CMD_TIMEOUT) {
            return SF_ERR_TIMEOUT;
        }
        if (status & SD_SR_CARD_REMOVE) {
            return SF_ERR_IO;
        }
        /* R3 carries an OCR and has no response CRC. */
        if ((status & SD_SR_CMD_RSP_CRC) && type != SD_R3) {
            return SF_ERR_IO;
        }
        if (type == SD_NONE && (status & (SD_SR_CMD_SENT | SD_SR_CMD_DONE))) {
            return SF_OK;
        }
        if (!(status & SD_SR_CMD_DONE)) {
            continue;
        }
        if (type != SD_R2 && type != SD_R3 && ll_sdmmc_get_rsp_index(regs) != index) {
            return SF_ERR_IO;
        }
        uint32_t word = regs->RAR1;
        if ((type == SD_R1 && (word & 0xfff9e008u)) || (type == SD_R6 && (word & 0xe000u))) {
            return SF_ERR_IO;
        }
        if (response) {
            response[0] = word;
            if (type == SD_R2) {
                response[1] = regs->RAR2;
                response[2] = regs->RAR3;
                response[3] = regs->RAR4;
            }
        }
        return SF_OK;
    }
    return SF_ERR_TIMEOUT;
}

sf_err_t sf_sdmmc_block(sf_sdcard_handle_t card, uint32_t address, uint8_t *rx, const uint8_t *tx)
{
    SD_TypeDef *regs = card->controller->regs;
    const uint32_t last = SF_SDCARD_SECTOR_SIZE - 1;
    WRITE_REG(regs->DCR, 0);
    ll_sdmmc_clear_status(regs, DATA_EVENTS);
    WRITE_REG(regs->DLR, last);
    uint32_t control = (last << SD_DCR_BLOCK_SIZE_Pos) | SD_DCR_TRAN_DATA_EN | card->wires;
    /* Arm RX before CMD17. For CMD24 wait for an accepted R1 before TX. */
    WRITE_REG(regs->DCR, control | (rx ? SD_DCR_R_WN | SD_DCR_DATA_START : 0));
    sf_err_t err = sf_sdmmc_command(card, rx ? 17 : 24, address, SD_R1, NULL);
    if (err != SF_OK) {
        return err;
    }
    if (tx) {
        ll_sdmmc_start_data(regs);
        for (unsigned i = 0; i < SF_SDCARD_SECTOR_SIZE; i += 4) {
            uint32_t word;
            memcpy(&word, tx + i, sizeof(word));
            ll_sdmmc_write_fifo(regs, word);
        }
    }
    sleep_until_data(card);
    bool transferred = false;
    for (uint32_t polls = SF_CLOCK_HCLK_MAX_HZ / 8; polls; --polls) {
        uint32_t status = ll_sdmmc_get_status(regs);
        if (status & SD_SR_DATA_TIMEOUT) {
            return SF_ERR_TIMEOUT;
        }
        if (status & (DATA_ERRORS | SD_SR_CARD_REMOVE)) {
            return SF_ERR_IO;
        }
        if (!transferred) {
            if (!(status & SD_SR_DATA_DONE)) {
                continue;
            }
            if (rx) {
                for (unsigned i = 0; i < SF_SDCARD_SECTOR_SIZE; i += 4) {
                    uint32_t word = ll_sdmmc_read_fifo(regs);
                    memcpy(rx + i, &word, sizeof(word));
                }
            }
            /* DATA_DONE makes RX data available. Recheck errors after the
             * FIFO accesses and wait for the host to release the data path
             * before clearing status, reprogramming DCR or issuing CMD13. */
            transferred = true;
            continue;
        }
        if (!(status & SD_SR_DATA_BUSY)) {
            WRITE_REG(regs->DCR, 0);
            ll_sdmmc_clear_status(regs, DATA_EVENTS);
            return SF_OK;
        }
    }
    return SF_ERR_TIMEOUT;
}
