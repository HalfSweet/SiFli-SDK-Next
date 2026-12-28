#include "components/uart_driver/port.h"

static struct sf_uart uart1, uart2, uart3;
sf_uart_handle_t sf_uart1_irq_owner, sf_uart2_irq_owner, sf_uart3_irq_owner;

const sf_uart_controller_t sf_uart1 = {
    &sf_uart_hw1, &uart1, &sf_uart1_irq_owner, SF_DMA_UART1_TX, SF_DMA_UART1_RX, 1,
};
const sf_uart_controller_t sf_uart2 = {
    &sf_uart_hw2, &uart2, &sf_uart2_irq_owner, SF_DMA_UART2_TX, SF_DMA_UART2_RX, 2,
};
const sf_uart_controller_t sf_uart3 = {
    &sf_uart_hw3, &uart3, &sf_uart3_irq_owner, SF_DMA_UART3_TX, SF_DMA_UART3_RX, 3,
};

sf_err_t sf_uart_open(const sf_uart_controller_t *controller, const sf_uart_config_t *config,
                      sf_uart_handle_t *out)
{
    if (!controller || !config || !out || !config->baud_rate) {
        return SF_ERR_INVALID_ARG;
    }
    sf_uart_handle_t uart = controller->handle;
    sf_err_t status = sf_driver_port_claim(&uart->port, controller->number);
    if (status != SF_OK) {
        return status;
    }
    status = sf_uart_hw_open(controller->hw, config->baud_rate, config->inherit, &uart->saved);
    if (status != SF_OK) {
        sf_driver_port_release(&uart->port);
        return status;
    }
    uart->controller = controller;
    *out = uart;
    return SF_OK;
}

sf_err_t sf_uart_port_lock(sf_uart_handle_t uart, unsigned directions, uint32_t wait_ms)
{
    if (!uart) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t status = sf_driver_port_lock(&uart->port, wait_ms);
    if (status == SF_OK && (atomic_load(&uart->active) & directions)) {
        sf_driver_port_unlock(&uart->port);
        return SF_ERR_BUSY;
    }
    return status;
}

sf_err_t sf_uart_close(sf_uart_handle_t uart)
{
    sf_err_t status = sf_uart_port_lock(uart, SF_UART_TX | SF_UART_RX, 0);
    if (status != SF_OK) {
        return status;
    }
    sf_uart_hw_close(uart->controller->hw, &uart->saved);
    sf_driver_port_unlock(&uart->port);
    sf_driver_port_release(&uart->port);
    return SF_OK;
}

sf_err_t sf_uart_write(sf_uart_handle_t uart, const void *data, size_t length, uint32_t wait_ms)
{
    if (!data || !length) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t status = sf_uart_port_lock(uart, SF_UART_TX, wait_ms);
    if (status == SF_OK) {
        status = sf_uart_hw_write(uart->controller->hw, data, length) ? SF_OK : SF_ERR_TIMEOUT;
        sf_driver_port_unlock(&uart->port);
    }
    return status;
}

sf_err_t sf_uart_write_string(sf_uart_handle_t uart, const char *text, uint32_t wait_ms)
{
    if (!text) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t status = sf_uart_port_lock(uart, SF_UART_TX, wait_ms);
    if (status == SF_OK) {
        status = sf_uart_hw_write_string(uart->controller->hw, text) ? SF_OK : SF_ERR_TIMEOUT;
        sf_driver_port_unlock(&uart->port);
    }
    return status;
}

sf_err_t sf_uart_read(sf_uart_handle_t uart, void *data, size_t capacity, size_t *received,
                      uint32_t wait_ms)
{
    if (!received) {
        return SF_ERR_INVALID_ARG;
    }
    *received = 0;
    if (!data || !capacity) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t status = sf_uart_port_lock(uart, SF_UART_RX, wait_ms);
    if (status == SF_OK) {
        status =
            sf_uart_hw_read(uart->controller->hw, data, capacity, received) ? SF_OK : SF_ERR_IO;
        sf_driver_port_unlock(&uart->port);
    }
    return status;
}
