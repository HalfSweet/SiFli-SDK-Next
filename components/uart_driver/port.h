#ifndef SF_UART_PORT_H
#define SF_UART_PORT_H

#include "components/uart_driver/uart_driver.h"
#include "components/dma/dma.h"
#include "components/driver/port.h"
#include "components/uart/uart.h"
#include <stdatomic.h>

enum { SF_UART_TX = 1u, SF_UART_RX = 2u };

typedef struct {
    sf_uart_handle_t uart;
    sf_dma_channel_t channel;
    sf_dma_callback_t callback;
    void *user;
} sf_uart_transfer_t;

struct sf_uart_controller {
    const sf_uart_hw_t *hw;
    sf_uart_handle_t handle;
    sf_uart_handle_t *irq_owner;
    sf_dma_request_t tx, rx;
    uint8_t number;
};

struct sf_uart {
    sf_driver_port_t port;
    const sf_uart_controller_t *controller;
    sf_uart_hw_state_t saved;
    atomic_uint active;
    sf_uart_transfer_t tx, rx;
};

/* Only publish a handle while this driver owns the USART interrupt. */
extern sf_uart_handle_t sf_uart1_irq_owner, sf_uart2_irq_owner, sf_uart3_irq_owner;

sf_err_t sf_uart_port_lock(sf_uart_handle_t uart, unsigned directions, uint32_t wait_ms);

#endif
