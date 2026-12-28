/* SF32LB57 HCPU UART */
#include "components/uart/uart.h"
#include "components/uart/dma.h"
#include "components/clock/gate.h"

#include "ll_usart.h"

struct sf_uart_hw {
    USART_TypeDef *regs;
    IRQn_Type irq;
    sf_gate_t gate;
};

const sf_uart_hw_t sf_uart_hw1 = {hwp_usart1, USART1_IRQn, SF_GATE_USART1};
const sf_uart_hw_t sf_uart_hw2 = {hwp_usart2, USART2_IRQn, SF_GATE_USART2};
const sf_uart_hw_t sf_uart_hw3 = {hwp_usart3, USART3_IRQn, SF_GATE_USART3};

enum {
    RX_ERRORS = USART_ISR_PE | USART_ISR_FE | USART_ISR_NF | USART_ISR_ORE,
    FRAME = USART_CR1_TE | USART_CR1_RE | LL_USART_DATAWIDTH_8B,
    POLLS = 100000,
};

void sf_uart_hw_close(const sf_uart_hw_t *hw, const sf_uart_hw_state_t *saved)
{
    if (saved->inherit) {
        return;
    }
    USART_TypeDef *regs = hw->regs;
    CLEAR_BIT(regs->CR1, USART_CR1_UE);
    WRITE_REG(regs->CR2, saved->cr2);
    WRITE_REG(regs->CR3, saved->cr3);
    WRITE_REG(regs->CR1, saved->cr1);
    WRITE_REG(regs->MISCR, saved->miscr);
    WRITE_REG(regs->BRR, saved->brr);
    sf_clock_disable(hw->gate);
}

sf_err_t sf_uart_hw_open(const sf_uart_hw_t *hw, uint32_t baud_rate, bool inherit,
                         sf_uart_hw_state_t *saved)
{
    if (!hw || !baud_rate || !saved) {
        return SF_ERR_INVALID_ARG;
    }
    /* LL uses oversampling by eight if the 16x divider would be too small.
     * Reject values outside the hardware range before the LL masks BRR. */
    bool over8 = baud_rate > LL_USART_PERIPHCLK_HZ / 16;
    uint32_t brr = (over8 ? 2 * LL_USART_PERIPHCLK_HZ : LL_USART_PERIPHCLK_HZ) / baud_rate;
    if (brr < 16 || brr > (USART_BRR_INT | USART_BRR_FRAC)) {
        return SF_ERR_NOT_SUPPORTED;
    }
    USART_TypeDef *regs = hw->regs;
    saved->inherit = inherit;
    sf_clock_enable(hw->gate);
    if (inherit) {
        /* The stream may already be receiving its first byte. It cannot be shared
         * with another DMA or interrupt owner. */
        if (sf_uart_hw_irq_busy(hw) || READ_BIT(regs->CR3, USART_CR3_DMAR | USART_CR3_DMAT)) {
            return SF_ERR_BUSY;
        }
        uint32_t mask = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_M | USART_CR1_PCE |
                        USART_CR1_OVER8;
        uint32_t expected = FRAME | USART_CR1_UE | (over8 ? USART_CR1_OVER8 : 0);
        if (READ_BIT(regs->CR1, mask) != expected ||
            READ_BIT(regs->CR2, USART_CR2_STOP | USART_CR2_LINEN | USART_CR2_CLKEN) ||
            READ_BIT(regs->CR3, USART_CR3_SCEN | USART_CR3_HDSEL | USART_CR3_IREN) ||
            READ_REG(regs->BRR) != brr) {
            return SF_ERR_INVALID_STATE;
        }
        return SF_OK;
    }
    saved->cr1 = READ_REG(regs->CR1);
    saved->cr2 = READ_REG(regs->CR2);
    saved->cr3 = READ_REG(regs->CR3);
    saved->brr = READ_REG(regs->BRR);
    saved->miscr = READ_REG(regs->MISCR);
    CLEAR_BIT(regs->CR1, USART_CR1_UE);
    WRITE_REG(regs->CR2, 0);
    WRITE_REG(regs->CR3, 0);
    WRITE_REG(regs->CR1, FRAME | USART_CR1_UE);
    /* SiFli-SDK 32afb7f63 HAL_UART_Init programs BRR after enabling UE. */
    ll_usart_config_baudrate(regs, baud_rate);
    /* Do not wait for TEACK or REACK. SF32LB57 never sets them, and that SDK skips the wait. */
    return SF_OK;
}

static bool wait_tx(const sf_uart_hw_t *hw, uint32_t flag)
{
    /* At 240 MHz a complete 8N1 frame takes up to 50 HCLK cycles per BRR
     * count. Give low baud rates a full frame even with the fastest CPU. */
    uint32_t frame = READ_REG(hw->regs->BRR) * 64u;
    for (uint32_t left = frame > POLLS ? frame : POLLS; left; --left) {
        if (ll_usart_get_isr(hw->regs) & flag) {
            return true;
        }
    }
    return false;
}

static bool send_byte(const sf_uart_hw_t *hw, uint8_t value)
{
    if (!wait_tx(hw, USART_ISR_TXE)) {
        return false;
    }
    ll_usart_transmit_data8(hw->regs, value);
    return true;
}

bool sf_uart_hw_drain(const sf_uart_hw_t *hw)
{
    return wait_tx(hw, USART_ISR_TC);
}

bool sf_uart_hw_write_string(const sf_uart_hw_t *hw, const char *line)
{
    while (*line) {
        if (!send_byte(hw, (uint8_t)*line++)) {
            return false;
        }
    }
    return sf_uart_hw_drain(hw);
}

bool sf_uart_hw_write(const sf_uart_hw_t *hw, const uint8_t *data, size_t length)
{
    for (size_t i = 0; i < length; ++i) {
        if (!send_byte(hw, data[i])) {
            return false;
        }
    }
    return sf_uart_hw_drain(hw);
}

static bool discard_rx_error(USART_TypeDef *regs, uint32_t status)
{
    if (!(status & RX_ERRORS)) {
        return false;
    }
    if (status & USART_ISR_RXNE) {
        (void)ll_usart_receive_data8(regs);
    }
    WRITE_REG(regs->ICR, status & RX_ERRORS);
    return true;
}

bool sf_uart_hw_read(const sf_uart_hw_t *hw, uint8_t *data, size_t capacity, size_t *received)
{
    *received = 0;
    while (*received < capacity) {
        uint32_t status = ll_usart_get_isr(hw->regs);
        if (discard_rx_error(hw->regs, status)) {
            return false;
        }
        if (!(status & USART_ISR_RXNE)) {
            break;
        }
        data[(*received)++] = ll_usart_receive_data8(hw->regs);
    }
    return true;
}

bool sf_uart_hw_wait_byte(const sf_uart_hw_t *hw, uint8_t value)
{
    /* ROM debug and the console share the same physical wires. */
    for (uint32_t left = 12000000; left; --left) {
        uint32_t status = ll_usart_get_isr(hw->regs);
        if (discard_rx_error(hw->regs, status)) {
            continue;
        }
        if ((status & USART_ISR_RXNE) && ll_usart_receive_data8(hw->regs) == value) {
            return true;
        }
    }
    return false;
}

bool sf_uart_hw_dma_tx_active(const sf_uart_hw_t *hw)
{
    return READ_BIT(hw->regs->CR3, USART_CR3_DMAT) ||
           READ_BIT(hw->regs->CR1, USART_CR1_TCIE | USART_CR1_TXEIE);
}

void sf_uart_hw_dma_tx_begin(const sf_uart_hw_t *hw)
{
    ll_usart_clear_flag_tc(hw->regs);
    ll_usart_enable_dma_tx(hw->regs);
}

void sf_uart_hw_dma_tx_disable(const sf_uart_hw_t *hw)
{
    ll_usart_disable_dma_tx(hw->regs);
    CLEAR_BIT(hw->regs->CR1, USART_CR1_TCIE);
}

void sf_uart_hw_dma_tx_wait_tc(const sf_uart_hw_t *hw)
{
    /* TC can already be set. Enabling its interrupt also handles that case. */
    ll_usart_disable_dma_tx(hw->regs);
    SET_BIT(hw->regs->CR1, USART_CR1_TCIE);
}

bool sf_uart_hw_dma_tx_complete(const sf_uart_hw_t *hw)
{
    return READ_BIT(hw->regs->CR1, USART_CR1_TCIE) && (ll_usart_get_isr(hw->regs) & USART_ISR_TC);
}

bool sf_uart_hw_dma_rx_active(const sf_uart_hw_t *hw)
{
    return READ_BIT(hw->regs->CR3, USART_CR3_DMAR | USART_CR3_EIE) ||
           READ_BIT(hw->regs->CR1, USART_CR1_PEIE | USART_CR1_RXNEIE);
}

void sf_uart_hw_dma_rx_begin(const sf_uart_hw_t *hw)
{
    SET_BIT(hw->regs->CR1, USART_CR1_PEIE);
    SET_BIT(hw->regs->CR3, USART_CR3_DMAR | USART_CR3_EIE);
}

bool sf_uart_hw_dma_rx_fault(const sf_uart_hw_t *hw)
{
    return (ll_usart_get_isr(hw->regs) & RX_ERRORS) != 0;
}

void sf_uart_hw_dma_rx_disable(const sf_uart_hw_t *hw)
{
    CLEAR_BIT(hw->regs->CR3, USART_CR3_DMAR | USART_CR3_EIE);
    CLEAR_BIT(hw->regs->CR1, USART_CR1_PEIE);
}

bool sf_uart_hw_dma_rx_clear_error(const sf_uart_hw_t *hw)
{
    return discard_rx_error(hw->regs, ll_usart_get_isr(hw->regs));
}

bool sf_uart_hw_irq_busy(const sf_uart_hw_t *hw)
{
    /* Both directions share a vector. An unrelated enabled source such as
     * TXE can keep it asserted even when the only client wants RX. */
    const uint32_t cr1 = USART_CR1_IDLEIE | USART_CR1_RXNEIE | USART_CR1_TCIE | USART_CR1_TXEIE |
                         USART_CR1_PEIE | USART_CR1_CMIE | USART_CR1_RTOIE | USART_CR1_EOBIE;
    const uint32_t cr3 = USART_CR3_EIE | USART_CR3_CTSIE | USART_CR3_WUFIE | USART_CR3_TCBGTIE;
    return NVIC_GetEnableIRQ(hw->irq) || READ_BIT(hw->regs->CR1, cr1) ||
           READ_BIT(hw->regs->CR2, USART_CR2_LBDIE) || READ_BIT(hw->regs->CR3, cr3);
}

void sf_uart_hw_irq_enable(const sf_uart_hw_t *hw)
{
    NVIC_SetPriority(hw->irq, 5);
    NVIC_ClearPendingIRQ(hw->irq);
    NVIC_EnableIRQ(hw->irq);
}

void sf_uart_hw_irq_disable(const sf_uart_hw_t *hw)
{
    NVIC_DisableIRQ(hw->irq);
    NVIC_ClearPendingIRQ(hw->irq);
}
