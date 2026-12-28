#ifndef SF_SDCARD_INTERNAL_H
#define SF_SDCARD_INTERNAL_H

#include "components/sdcard/sdcard.h"
#include "components/clock/clock.h"
#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "components/driver/port.h"
#include "components/runtime/semaphore.h"
#include "ll_sdmmc.h"

struct sf_sdcard {
    sf_driver_port_t port;
    const sf_sdmmc_controller_t *controller;
    sf_sdcard_info_t info;
    uint32_t rca;
    uint32_t divider;
    uint32_t wanted_hz; /* The limit that the divider keeps. */
    sf_clock_client_t clock;
    uint32_t wires;
    bool failed;
    sf_sem_t data_ready;
};

struct sf_sdmmc_controller {
    SD_TypeDef *regs;
    sf_gate_t gate;
    IRQn_Type irq;
    sf_sdcard_handle_t card;
};

typedef enum { SD_NONE, SD_R1, SD_R2, SD_R3, SD_R6, SD_R7 } sf_sd_response_t;

bool sf_sdmmc_valid(const sf_sdmmc_controller_t *controller);
bool sf_sdmmc_valid_card(sf_sdcard_handle_t card);
sf_err_t sf_sdmmc_start(const sf_sdmmc_controller_t *controller);
void sf_sdmmc_stop(sf_sdcard_handle_t card);
uint32_t sf_sdmmc_speed(sf_sdcard_handle_t card, uint32_t hz);
/* Gate the card clock between transfers. */
void sf_sdmmc_run(sf_sdcard_handle_t card, bool on);
sf_err_t sf_sdmmc_command(sf_sdcard_handle_t card, unsigned index, uint32_t arg,
                          sf_sd_response_t type, uint32_t *response);
sf_err_t sf_sdmmc_block(sf_sdcard_handle_t card, uint32_t address, uint8_t *rx, const uint8_t *tx);

#endif
