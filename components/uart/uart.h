#ifndef SF_UART_HW_H
#define SF_UART_HW_H

#include "components/driver/error.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_uart_hw sf_uart_hw_t;
extern const sf_uart_hw_t sf_uart_hw1;
extern const sf_uart_hw_t sf_uart_hw2;
extern const sf_uart_hw_t sf_uart_hw3;

/* Kept by the exclusive controller owner until close. */
typedef struct {
    uint32_t cr1, cr2, cr3, brr, miscr;
    bool inherit;
} sf_uart_hw_state_t;

sf_err_t sf_uart_hw_open(const sf_uart_hw_t *hw, uint32_t baud_rate, bool inherit,
                         sf_uart_hw_state_t *saved);
void sf_uart_hw_close(const sf_uart_hw_t *hw, const sf_uart_hw_state_t *saved);

/* Single-owner access. A ROM handoff may use the polling operations before
 * runtime initialization. The byte loops do not configure clocks or pins. */
bool sf_uart_hw_wait_byte(const sf_uart_hw_t *hw, uint8_t value);
bool sf_uart_hw_drain(const sf_uart_hw_t *hw);
bool sf_uart_hw_write_string(const sf_uart_hw_t *hw, const char *line);
bool sf_uart_hw_write(const sf_uart_hw_t *hw, const uint8_t *data, size_t length);
bool sf_uart_hw_read(const sf_uart_hw_t *hw, uint8_t *data, size_t capacity, size_t *received);

#ifdef __cplusplus
}
#endif

#endif
