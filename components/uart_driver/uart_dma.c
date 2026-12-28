#include "components/uart_driver/uart_dma.h"
#include "components/uart_driver/port.h"
#include "components/dma/dma.h"
#include "components/dma/irq.h"
#include "components/uart/dma.h"
#include "components/uart/uart.h"

static sf_err_t write_dma(sf_uart_handle_t uart, const void *data, size_t size)
{
    const sf_uart_hw_t *hw = uart->controller->hw;
    if (sf_uart_hw_dma_tx_active(hw)) {
        return SF_ERR_BUSY;
    }
    sf_dma_channel_t channel;
    sf_err_t status = sf_dma_acquire(uart->controller->tx, &channel);
    if (status != SF_OK) {
        return status;
    }
    status = sf_dma_start_tx(channel, data, size);
    if (status == SF_OK) {
        /* An asynchronous RX completion can also update CR3. */
        uint32_t mask = sf_dma_irq_save();
        sf_uart_hw_dma_tx_begin(hw);
        sf_dma_irq_restore(mask);
        status = sf_dma_wait(channel);
        mask = sf_dma_irq_save();
        sf_uart_hw_dma_tx_disable(hw);
        sf_dma_irq_restore(mask);
        bool drained = sf_uart_hw_drain(hw);
        if (status == SF_OK && !drained) {
            status = SF_ERR_TIMEOUT;
        }
    }
    sf_err_t released = sf_dma_release(channel);
    return status == SF_OK ? released : status;
}

sf_err_t sf_uart_write_dma(sf_uart_handle_t uart, const void *data, size_t size, uint32_t wait_ms)
{
    if (!uart || !data || !size || size > SF_DMA_MAX_SIZE) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t status = sf_uart_port_lock(uart, SF_UART_TX, wait_ms);
    if (status == SF_OK) {
        status = write_dma(uart, data, size);
        sf_driver_port_unlock(&uart->port);
    }
    return status;
}
