#ifndef SF_SPI_HW_H
#define SF_SPI_HW_H

#include "components/driver/error.h"
#include "components/spi/cs.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_spi_hw sf_spi_hw_t;
extern const sf_spi_hw_t sf_spi_hw1;
extern const sf_spi_hw_t sf_spi_hw2;

typedef struct {
    uint8_t mode;
    uint8_t divider;
    bool loopback;
    sf_spi_cs_t cs;
} sf_spi_target_t;

/* Single-owner hardware adapter. The caller owns the external wiring. */
sf_err_t sf_spi_hw_open(const sf_spi_hw_t *hw);
void sf_spi_hw_close(const sf_spi_hw_t *hw);
sf_err_t sf_spi_target_init(sf_spi_target_t *target, bool loopback, uint32_t clock_hz, uint8_t mode,
                            sf_spi_cs_t cs);

/* After begin, either poll bytes or enable requests for two armed DMA
 * channels. Always finish to deassert CS and recover from any failure. */
void sf_spi_hw_begin(const sf_spi_hw_t *hw, const sf_spi_target_t *target);
sf_err_t sf_spi_hw_poll(const sf_spi_hw_t *hw, const uint8_t *tx, uint8_t *rx, size_t size);
void sf_spi_hw_dma_requests(const sf_spi_hw_t *hw, bool enable);
void sf_spi_hw_error_irq(const sf_spi_hw_t *hw, bool enable);
bool sf_spi_hw_has_error(const sf_spi_hw_t *hw);
sf_err_t sf_spi_hw_finish(const sf_spi_hw_t *hw, const sf_spi_target_t *target, sf_err_t result);

#ifdef __cplusplus
}
#endif

#endif
