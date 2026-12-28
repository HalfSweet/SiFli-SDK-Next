#ifndef SF_SDCARD_H
#define SF_SDCARD_H

#include "components/driver/error.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_sdmmc_controller sf_sdmmc_controller_t;
extern const sf_sdmmc_controller_t sf_sdmmc1;
extern const sf_sdmmc_controller_t sf_sdmmc2; /* SF32LB57 only. */

typedef struct sf_sdcard *sf_sdcard_handle_t;
enum { SF_SDCARD_SECTOR_SIZE = 512 };

typedef struct {
    uint32_t clock_hz; /* Maximum transfer clock, 400 kHz through 25 MHz. */
    uint8_t bus_width; /* One or four data wires. */
} sf_sdcard_config_t;

typedef struct {
    uint64_t sector_count;
    uint32_t clock_hz;
    bool high_capacity;   /* SDHC/SDXC block addressing. */
    bool write_protected; /* Permanent or temporary CSD flag. */
} sf_sdcard_info_t;

/* Native SD memory cards responding to CMD8. Route the bus and supply
 * power first. One owner serializes open and close. Task context only. */
sf_err_t sf_sdcard_open(const sf_sdmmc_controller_t *controller, const sf_sdcard_config_t *config,
                        sf_sdcard_handle_t *out);
sf_err_t sf_sdcard_info(sf_sdcard_handle_t card, sf_sdcard_info_t *out);
/* Nonempty requests use 512-byte logical sectors, including on SDSC cards.
 * Buffers may be unaligned. On a transport failure earlier sectors may have
 * completed. Close and reopen before further I/O. */
sf_err_t sf_sdcard_read(sf_sdcard_handle_t card, uint32_t first, void *buffer, size_t sectors);
sf_err_t sf_sdcard_write(sf_sdcard_handle_t card, uint32_t first, const void *buffer,
                         size_t sectors);
sf_err_t sf_sdcard_close(sf_sdcard_handle_t card);

#ifdef __cplusplus
}
#endif
#endif
