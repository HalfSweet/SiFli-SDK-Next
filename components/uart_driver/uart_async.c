#include "components/uart_driver/uart_dma.h"
#include "components/uart_driver/port.h"
#include "components/dma/dma.h"
#include "components/dma/irq.h"
#include "components/power/lock.h"
#include "components/uart/dma.h"

/* Each USART and its DMA channels share an IRQ priority. Task-side state
 * changes mask IRQs briefly. Neither ISR takes a task lock. */
static void finish(sf_uart_transfer_t *transfer, sf_dma_event_t event, bool notify)
{
    sf_uart_handle_t uart = transfer->uart;
    const sf_uart_hw_t *hw = uart->controller->hw;
    bool transmit = transfer == &uart->tx;
    if (transmit) {
        sf_uart_hw_dma_tx_disable(hw);
    } else {
        sf_uart_hw_dma_rx_disable(hw);
    }
    sf_dma_cancel(transfer->channel);
    /* Consume a bad byte only after DMA has stopped reading RDR. */
    if (!transmit && sf_uart_hw_dma_rx_clear_error(hw)) {
        event = SF_DMA_ERROR;
    }
    sf_dma_release(transfer->channel);
    sf_dma_callback_t cb = transfer->callback;
    transfer->callback = NULL;
    unsigned direction = transmit ? SF_UART_TX : SF_UART_RX;
    if (atomic_fetch_and(&uart->active, ~direction) == direction) {
        sf_uart_hw_irq_disable(hw);
        *uart->controller->irq_owner = NULL;
        sf_power_release();
    }
    if (notify) {
        cb(event, transfer->user);
    }
}

static void dma_event(sf_dma_event_t event, void *user)
{
    sf_uart_transfer_t *transfer = user;
    if (!transfer->callback) {
        return;
    }
    sf_uart_handle_t uart = transfer->uart;
    const sf_uart_hw_t *hw = uart->controller->hw;
    if (transfer == &uart->rx && sf_uart_hw_dma_rx_fault(hw)) {
        event = SF_DMA_ERROR;
    }
    if (transfer == &uart->tx && event == SF_DMA_DONE) {
        /* The last byte reached the UART FIFO. TC reports the last stop bit. */
        sf_uart_hw_dma_tx_wait_tc(hw);
    } else if (event == SF_DMA_DONE || event == SF_DMA_ERROR) {
        finish(transfer, event, true);
    } else {
        transfer->callback(event, transfer->user);
    }
}

static void handle_irq(sf_uart_handle_t uart)
{
    if (!uart) {
        return;
    }
    const sf_uart_hw_t *hw = uart->controller->hw;
    if (uart->rx.callback && sf_uart_hw_dma_rx_fault(hw)) {
        finish(&uart->rx, SF_DMA_ERROR, true);
    }
    if (uart->tx.callback && sf_uart_hw_dma_tx_complete(hw)) {
        finish(&uart->tx, SF_DMA_DONE, true);
    }
}

void USART1_IRQHandler(void)
{
    handle_irq(sf_uart1_irq_owner);
}

void USART2_IRQHandler(void)
{
    handle_irq(sf_uart2_irq_owner);
}

void USART3_IRQHandler(void)
{
    handle_irq(sf_uart3_irq_owner);
}

static bool busy(sf_uart_handle_t uart, bool transmit)
{
    const sf_uart_hw_t *hw = uart->controller->hw;
    if (!atomic_load(&uart->active) && sf_uart_hw_irq_busy(hw)) {
        return true;
    }
    return transmit ? sf_uart_hw_dma_tx_active(hw) : sf_uart_hw_dma_rx_active(hw);
}

static sf_err_t arm(sf_uart_handle_t uart, void *dst, const void *src, size_t size, bool circular,
                    sf_dma_callback_t cb, void *user)
{
    const sf_uart_controller_t *controller = uart->controller;
    const sf_uart_hw_t *hw = controller->hw;
    if (busy(uart, src != NULL)) {
        return SF_ERR_BUSY;
    }
    sf_dma_channel_t channel;
    sf_err_t status = sf_dma_acquire(src ? controller->tx : controller->rx, &channel);
    if (status != SF_OK) {
        return status;
    }
    uint32_t mask = sf_dma_irq_save();
    /* Allocation may have blocked. Recheck ownership before arming either IRQ. */
    if (busy(uart, src != NULL)) {
        sf_dma_irq_restore(mask);
        sf_dma_release(channel);
        return SF_ERR_BUSY;
    }
    sf_uart_transfer_t *transfer = src ? &uart->tx : &uart->rx;
    *transfer = (sf_uart_transfer_t){uart, channel, cb, user};
    status = src ? sf_dma_tx_async(channel, src, size, circular, dma_event, transfer)
                 : sf_dma_rx_async(channel, dst, size, circular, dma_event, transfer);
    if (status == SF_OK) {
        if (!atomic_fetch_or(&uart->active, src ? SF_UART_TX : SF_UART_RX)) {
            sf_power_acquire(); /* DMA finishes before the last stop bit. */
            *controller->irq_owner = uart;
            sf_uart_hw_irq_enable(hw);
        }
        if (src) {
            sf_uart_hw_dma_tx_begin(hw);
        } else {
            sf_uart_hw_dma_rx_begin(hw);
        }
    } else {
        transfer->callback = NULL;
        sf_dma_release(channel);
    }
    sf_dma_irq_restore(mask);
    return status;
}

static sf_err_t start(sf_uart_handle_t uart, void *dst, const void *src, size_t size, bool circular,
                      sf_dma_callback_t cb, void *user)
{
    if ((!dst && !src) || !cb || !size || size > SF_DMA_MAX_SIZE || (circular && (size & 1u))) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t status = sf_uart_port_lock(uart, src ? SF_UART_TX : SF_UART_RX, 0);
    if (status == SF_OK) {
        status = arm(uart, dst, src, size, circular, cb, user);
        sf_driver_port_unlock(&uart->port);
    }
    return status;
}

sf_err_t sf_uart_write_async(sf_uart_handle_t uart, const void *data, size_t size,
                             sf_dma_callback_t cb, void *user)
{
    return start(uart, NULL, data, size, false, cb, user);
}

sf_err_t sf_uart_read_async(sf_uart_handle_t uart, void *data, size_t size, sf_dma_callback_t cb,
                            void *user)
{
    return start(uart, data, NULL, size, false, cb, user);
}

sf_err_t sf_uart_start_tx_circular(sf_uart_handle_t uart, const void *data, size_t size,
                                   sf_dma_callback_t cb, void *user)
{
    return start(uart, NULL, data, size, true, cb, user);
}

sf_err_t sf_uart_start_rx_circular(sf_uart_handle_t uart, void *data, size_t size,
                                   sf_dma_callback_t cb, void *user)
{
    return start(uart, data, NULL, size, true, cb, user);
}

static sf_err_t stop(sf_uart_handle_t uart, bool transmit)
{
    sf_err_t status = sf_uart_port_lock(uart, 0, 0);
    if (status == SF_OK) {
        uint32_t mask = sf_dma_irq_save();
        sf_uart_transfer_t *transfer = transmit ? &uart->tx : &uart->rx;
        if (transfer->callback) {
            finish(transfer, SF_DMA_ERROR, false);
        }
        sf_dma_irq_restore(mask);
        sf_driver_port_unlock(&uart->port);
    }
    return status;
}

sf_err_t sf_uart_stop_tx(sf_uart_handle_t uart)
{
    return stop(uart, true);
}

sf_err_t sf_uart_stop_rx(sf_uart_handle_t uart)
{
    return stop(uart, false);
}
