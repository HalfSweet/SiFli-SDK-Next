#include "components/sdcard/internal.h"
#include "components/cmsis/cm33.h"
#include "components/runtime/time.h"

static sf_err_t app_command(sf_sdcard_handle_t card, unsigned index, uint32_t arg,
                            sf_sd_response_t type, uint32_t *out)
{
    uint32_t status;
    sf_err_t err = sf_sdmmc_command(card, 55, card->rca, SD_R1, &status);
    if (err != SF_OK) {
        return err;
    }
    return (status & (1u << 5)) ? sf_sdmmc_command(card, index, arg, type, out)
                                : SF_ERR_NOT_SUPPORTED;
}

static sf_err_t wait_ready(sf_sdcard_handle_t card)
{
    /* CMD13 reports both READY_FOR_DATA and the current state. DATA_DONE
     * may precede the end of a card's internal programming interval. */
    for (unsigned i = 0; i < 500; ++i) {
        uint32_t status;
        sf_err_t err = sf_sdmmc_command(card, 13, card->rca, SD_R1, &status);
        if (err != SF_OK) {
            return err;
        }
        if ((status & 0x1f00u) == 0x0900u) {
            return SF_OK;
        }
        sf_sleep_ms(2);
    }
    return SF_ERR_TIMEOUT;
}

static sf_err_t capacity(sf_sdcard_handle_t card)
{
    uint32_t csd[4];
    sf_err_t err = sf_sdmmc_command(card, 9, card->rca, SD_R2, csd);
    if (err != SF_OK) {
        return err;
    }
    /* RAR1 contains CSD[39:8]. The controller strips CRC and end bit.
     * RAR2..4 continue in ascending order, with [127:126] at bits 23:22. */
    unsigned version = (csd[3] >> 22) & 3;
    card->info.write_protected = (csd[0] & 0x30u) != 0;
    if (version == 1 && card->info.high_capacity) {
        uint32_t size = (csd[1] >> 8) & 0x3fffffu;
        card->info.sector_count = (uint64_t)(size + 1) * 1024;
    } else if (version == 0 && !card->info.high_capacity) {
        unsigned length = (csd[2] >> 8) & 15;
        uint32_t size = ((csd[2] & 3) << 10) | (csd[1] >> 22);
        unsigned multiplier = (csd[1] >> 7) & 7;
        if (length < 9 || length > 11) {
            return SF_ERR_NOT_SUPPORTED;
        }
        card->info.sector_count = (size + 1u) << (length + multiplier + 2 - 9);
        if (card->info.sector_count > (UINT64_C(1) << 32) / SF_SDCARD_SECTOR_SIZE) {
            return SF_ERR_NOT_SUPPORTED; /* Byte address must fit in a command argument. */
        }
    } else {
        return SF_ERR_NOT_SUPPORTED;
    }
    return SF_OK;
}

static sf_err_t identify(sf_sdcard_handle_t card)
{
    sf_sleep_ms(2); /* Supply at least 74 clocks at the identification rate. */
    sf_err_t err = sf_sdmmc_command(card, 0, 0, SD_NONE, NULL);
    if (err != SF_OK) {
        return err;
    }
    uint32_t response;
    err = sf_sdmmc_command(card, 8, 0x1aa, SD_R7, &response);
    if (err != SF_OK) {
        return err;
    }
    if ((response & 0xfff) != 0x1aa) {
        return SF_ERR_NOT_SUPPORTED;
    }
    /* A 3.3 V host requests high-capacity support and stays at default speed. */
    unsigned attempts = 500;
    do {
        err = app_command(card, 41, 0x40ff8000u, SD_R3, &response);
        if (err != SF_OK) {
            return err;
        }
        if (response & 0x80000000u) {
            break;
        }
        sf_sleep_ms(2);
    } while (--attempts);
    if (!attempts) {
        return SF_ERR_TIMEOUT;
    }
    if (!(response & 0x00ff8000u)) {
        return SF_ERR_NOT_SUPPORTED;
    }
    card->info.high_capacity = (response & 0x40000000u) != 0;
    err = sf_sdmmc_command(card, 2, 0, SD_R2, NULL);
    if (err == SF_OK) {
        err = sf_sdmmc_command(card, 3, 0, SD_R6, &response);
    }
    if (err != SF_OK) {
        return err;
    }
    card->rca = response & 0xffff0000u;
    if (!card->rca) {
        return SF_ERR_IO;
    }
    err = capacity(card);
    if (err == SF_OK) {
        err = sf_sdmmc_command(card, 7, card->rca, SD_R1, NULL);
    }
    if (err == SF_OK) {
        err = wait_ready(card);
    }
    if (err == SF_OK && !card->info.high_capacity) {
        err = sf_sdmmc_command(card, 16, SF_SDCARD_SECTOR_SIZE, SD_R1, NULL);
    }
    if (err == SF_OK && card->wires) {
        err = app_command(card, 6, 2, SD_R1, NULL);
    }
    return err;
}

/* Transfers hold the port, so a change waits for none and refuses instead. The card
 * clock stops until the divider matches HCLK again. A failed card has none. */
static sf_err_t clock_prepare(void *user, const sf_clock_rates_t *next)
{
    sf_sdcard_handle_t card = user;
    (void)next;
    sf_err_t err = sf_driver_port_lock(&card->port, 0);
    if (err == SF_OK && !card->failed) {
        sf_sdmmc_run(card, false);
    }
    return err;
}

static void clock_apply(void *user, const sf_clock_rates_t *now)
{
    sf_sdcard_handle_t card = user;
    (void)now;
    if (!card->failed) {
        card->info.clock_hz = sf_sdmmc_speed(card, card->wanted_hz);
    }
}

static void clock_finish(void *user)
{
    sf_sdcard_handle_t card = user;
    if (!card->failed) {
        sf_sdmmc_run(card, true);
    }
    sf_driver_port_unlock(&card->port);
}

sf_err_t sf_sdcard_open(const sf_sdmmc_controller_t *controller, const sf_sdcard_config_t *config,
                        sf_sdcard_handle_t *out)
{
    if (!sf_sdmmc_valid(controller) || !config || !out ||
        (config->bus_width != 1 && config->bus_width != 4) || config->clock_hz < 400000 ||
        config->clock_hz > 25000000) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_sdcard_handle_t card = controller->card;
    sf_err_t err = sf_driver_port_claim(&card->port, controller == &sf_sdmmc1 ? 1 : 2);
    if (err != SF_OK) {
        return err;
    }
    card->rca = 0;
    card->failed = false;
    card->wires = config->bus_width == 4 ? 1u << SD_DCR_WIRE_MODE_Pos : 0;
    /* The card needs its clock while identification sleeps between commands. The
     * lock keeps that clock from changing until the card is ready. */
    err = sf_driver_port_lock(&card->port, 0);
    if (err != SF_OK) {
        sf_driver_port_release(&card->port);
        return err;
    }
    card->clock = (sf_clock_client_t){clock_prepare, clock_apply, clock_finish, card, NULL};
    err = sf_clock_attach(&card->clock);
    if (err == SF_OK) {
        err = sf_sdmmc_start(controller);
        if (err == SF_OK) {
            err = identify(card);
            if (err == SF_OK) {
                card->info.clock_hz = sf_sdmmc_speed(card, config->clock_hz);
                *out = card;
            } else {
                sf_sdmmc_stop(card);
            }
        }
        if (err != SF_OK) {
            sf_clock_detach(&card->clock);
        }
    }
    sf_driver_port_unlock(&card->port);
    if (err != SF_OK) {
        sf_driver_port_release(&card->port);
    }
    return err;
}

static sf_err_t lock(sf_sdcard_handle_t card)
{
    if (!sf_sdmmc_valid_card(card)) {
        return SF_ERR_INVALID_ARG;
    }
    return __get_IPSR() ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&card->port, 0);
}

sf_err_t sf_sdcard_info(sf_sdcard_handle_t card, sf_sdcard_info_t *out)
{
    if (!out) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(card);
    if (err == SF_OK) {
        *out = card->info;
        sf_driver_port_unlock(&card->port);
    }
    return err;
}

static sf_err_t transfer(sf_sdcard_handle_t card, uint32_t first, uint8_t *rx, const uint8_t *tx,
                         size_t count)
{
    uintptr_t buffer = (uintptr_t)(rx ? rx : tx);
    if (!buffer || !count || count > SIZE_MAX / SF_SDCARD_SECTOR_SIZE ||
        count * SF_SDCARD_SECTOR_SIZE - 1 > UINTPTR_MAX - buffer) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(card);
    if (err != SF_OK) {
        return err;
    }
    if (card->failed) {
        err = SF_ERR_INVALID_STATE;
    } else if ((uint64_t)first + count > card->info.sector_count) {
        err = SF_ERR_INVALID_ARG;
    } else if (tx && card->info.write_protected) {
        err = SF_ERR_NOT_SUPPORTED;
    } else {
        for (size_t i = 0; i < count; ++i) {
            uint32_t addr =
                card->info.high_capacity ? first + i : (first + i) * SF_SDCARD_SECTOR_SIZE;
            size_t offset = i * SF_SDCARD_SECTOR_SIZE;
            err = sf_sdmmc_block(card, addr, rx ? rx + offset : NULL, tx ? tx + offset : NULL);
            if (err == SF_OK && tx) {
                err = wait_ready(card);
            }
            if (err != SF_OK) {
                /* Require a fresh handshake after a card removal or bus fault. */
                sf_sdmmc_stop(card);
                card->failed = true;
                break;
            }
        }
    }
    sf_driver_port_unlock(&card->port);
    return err;
}

sf_err_t sf_sdcard_read(sf_sdcard_handle_t card, uint32_t first, void *buffer, size_t sectors)
{
    return transfer(card, first, buffer, NULL, sectors);
}

sf_err_t sf_sdcard_write(sf_sdcard_handle_t card, uint32_t first, const void *buffer,
                         size_t sectors)
{
    return transfer(card, first, NULL, buffer, sectors);
}

sf_err_t sf_sdcard_close(sf_sdcard_handle_t card)
{
    sf_err_t err = lock(card);
    if (err == SF_OK) {
        if (!card->failed) {
            sf_sdmmc_stop(card);
        }
        sf_clock_detach(&card->clock);
        sf_driver_port_unlock(&card->port);
        sf_driver_port_release(&card->port);
    }
    return err;
}
