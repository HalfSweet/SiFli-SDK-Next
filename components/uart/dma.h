#ifndef SF_UART_HW_DMA_H
#define SF_UART_HW_DMA_H

#include "components/uart/uart.h"

#ifdef __cplusplus
extern "C" {
#endif

bool sf_uart_hw_dma_tx_active(const sf_uart_hw_t *hw);
void sf_uart_hw_dma_tx_begin(const sf_uart_hw_t *hw);
void sf_uart_hw_dma_tx_disable(const sf_uart_hw_t *hw);
void sf_uart_hw_dma_tx_wait_tc(const sf_uart_hw_t *hw);
bool sf_uart_hw_dma_tx_complete(const sf_uart_hw_t *hw);
bool sf_uart_hw_dma_rx_active(const sf_uart_hw_t *hw);
void sf_uart_hw_dma_rx_begin(const sf_uart_hw_t *hw);
bool sf_uart_hw_dma_rx_fault(const sf_uart_hw_t *hw);
void sf_uart_hw_dma_rx_disable(const sf_uart_hw_t *hw);
bool sf_uart_hw_dma_rx_clear_error(const sf_uart_hw_t *hw);
bool sf_uart_hw_irq_busy(const sf_uart_hw_t *hw);
void sf_uart_hw_irq_enable(const sf_uart_hw_t *hw);
void sf_uart_hw_irq_disable(const sf_uart_hw_t *hw);

#ifdef __cplusplus
}
#endif

#endif
