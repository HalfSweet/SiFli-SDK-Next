#ifndef SF_TEST_LL_USART_H
#define SF_TEST_LL_USART_H

#include <stdint.h>

enum {
    USART_CR1_UE = 1,
    USART_CR1_RE = 4,
    USART_CR1_TE = 8,
    USART_CR1_IDLEIE = 16,
    USART_CR1_RXNEIE = 32,
    USART_CR1_TCIE = 64,
    USART_CR1_TXEIE = 128,
    USART_CR1_PEIE = 256,
    USART_CR1_CMIE = 1u << 13,
    USART_CR1_RTOIE = 1u << 25,
    USART_CR1_EOBIE = 1u << 26,
    USART_CR2_LBDIE = 64,
    USART_CR3_EIE = 1,
    USART_CR3_DMAR = 64,
    USART_CR3_DMAT = 128,
    USART_CR3_CTSIE = 1u << 10,
    USART_CR3_WUFIE = 1u << 22,
    USART_CR3_TCBGTIE = 1u << 24,
    USART_ICR_TCCF = 64,
    USART_ISR_PE = 1,
    USART_ISR_FE = 2,
    USART_ISR_NF = 4,
    USART_ISR_ORE = 8,
    USART_ISR_RXNE = 32,
    USART_ISR_TC = 64,
    USART_ISR_TXE = 128,
    USART1_IRQn = 59,
    USART2_IRQn = 74,
    USART3_IRQn = 95,
    LL_USART_PERIPHCLK_HZ = 48000000,
    LL_USART_DATAWIDTH_8B = 2u << 27,
    USART_CR1_M = 3u << 27,
    USART_CR1_OVER8 = 1u << 14,
    USART_CR1_PCE = 1u << 10,
    USART_CR2_CLKEN = 1u << 11,
    USART_CR2_STOP = 3u << 12,
    USART_CR2_LINEN = 1u << 14,
    USART_CR3_IREN = 1u << 1,
    USART_CR3_HDSEL = 1u << 3,
    USART_CR3_SCEN = 1u << 5,
    USART_ISR_BUSY = 1u << 16,
    USART_BRR_INT = 0xfff0,
    USART_BRR_FRAC = 0xf,

};

typedef struct {
    uint32_t CR1, BRR, ICR, CR3, CR2, MISCR;
    unsigned irq_enabled, irq_pending, irq_priority;
} USART_TypeDef;

typedef int IRQn_Type;
extern USART_TypeDef usart, usart2, usart3;
#define hwp_usart1 (&usart)
#define hwp_usart2 (&usart2)
#define hwp_usart3 (&usart3)

static inline USART_TypeDef *irq_port(IRQn_Type irq)
{
    return irq == USART1_IRQn ? hwp_usart1 : irq == USART2_IRQn ? hwp_usart2 : hwp_usart3;
}

static inline void ll_usart_config_baudrate(USART_TypeDef *port, uint32_t rate)
{
    unsigned divisor = LL_USART_PERIPHCLK_HZ / rate;
    if (divisor < 16) {
        port->CR1 |= USART_CR1_OVER8;
        divisor = 2 * LL_USART_PERIPHCLK_HZ / rate;
    }
    port->BRR = divisor;
}
#define READ_BIT(reg, mask)             ((reg) & (mask))
#define READ_REG(reg)                   (reg)
#define WRITE_REG(reg, val)             ((reg) = (val))
#define SET_BIT(reg, mask)              ((reg) |= (mask))
#define CLEAR_BIT(reg, mask)            ((reg) &= ~(mask))
#define NVIC_GetEnableIRQ(irq)          (irq_port(irq)->irq_enabled)
#define NVIC_SetPriority(irq, priority) (irq_port(irq)->irq_priority = (priority))
#define NVIC_ClearPendingIRQ(irq)       (irq_port(irq)->irq_pending = 0)
#define NVIC_EnableIRQ(irq)             (irq_port(irq)->irq_enabled = 1)
#define NVIC_DisableIRQ(irq)            (irq_port(irq)->irq_enabled = 0)

uint32_t ll_usart_get_isr(USART_TypeDef *port);
uint8_t ll_usart_receive_data8(USART_TypeDef *port);
void ll_usart_transmit_data8(USART_TypeDef *port, uint8_t value);

static inline void ll_usart_clear_flag_tc(USART_TypeDef *port)
{
    port->ICR = USART_ICR_TCCF;
}

static inline void ll_usart_enable_dma_tx(USART_TypeDef *port)
{
    port->CR3 |= USART_CR3_DMAT;
}

static inline void ll_usart_disable_dma_tx(USART_TypeDef *port)
{
    port->CR3 &= ~USART_CR3_DMAT;
}

#endif
