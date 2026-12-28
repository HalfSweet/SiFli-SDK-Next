/* Deliver DMA and UART interrupts independently to exercise both completion orders. */
#include "components/uart_driver/uart_dma.h"
#include "components/dma/dma.h"
#include "ll_usart.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            exit(EXIT_FAILURE);                                                                    \
        }                                                                                          \
    } while (0)

void USART1_IRQHandler(void);

enum { TX = 1, RX, CR1 = 0x1000000d, CR3 = 0x200 };
USART_TypeDef usart = {.CR1 = CR1, .CR3 = CR3, .BRR = 48};
static uint32_t flags = USART_ISR_TXE | USART_ISR_TC;
static sf_uart_handle_t uart;
static uint8_t src[8], dst[8];
static sf_err_t start_status, acquire_status;
static bool claim_irq_on_acquire;

typedef struct {
    bool leased, running, circular;
    sf_dma_callback_t callback;
    void *user;
    sf_dma_event_t last;
    unsigned count;
} endpoint_t;
static endpoint_t endpoints[3];

uint32_t ll_usart_get_isr(USART_TypeDef *port)
{
    CHECK(port == &usart);
    return flags;
}

void ll_usart_transmit_data8(USART_TypeDef *port, uint8_t value)
{
    CHECK(port == &usart && value == 'x');
}

uint8_t ll_usart_receive_data8(USART_TypeDef *port)
{
    CHECK(port == &usart && (flags & USART_ISR_RXNE));
    CHECK(!endpoints[RX].running);
    flags &= ~USART_ISR_RXNE;
    return 42;
}

sf_err_t sf_dma_acquire(sf_dma_request_t request, sf_dma_channel_t *channel)
{
    CHECK(request == SF_DMA_UART1_TX || request == SF_DMA_UART1_RX);
    if (acquire_status == SF_OK) {
        channel->token = request == SF_DMA_UART1_TX ? TX : RX;
        CHECK(!endpoints[channel->token].leased);
        endpoints[channel->token].leased = true;
        if (claim_irq_on_acquire) {
            usart.CR1 |= USART_CR1_TXEIE;
        }
    }
    return acquire_status;
}

static sf_err_t arm(unsigned which, bool circular, sf_dma_callback_t cb, void *user)
{
    endpoint_t *ep = &endpoints[which];
    CHECK(ep->leased && !ep->running);
    CHECK(!(usart.CR3 & (which == TX ? USART_CR3_DMAT : USART_CR3_DMAR)));
    ep->callback = cb;
    ep->user = user;
    ep->running = start_status == SF_OK;
    ep->circular = circular;
    return start_status;
}

sf_err_t sf_dma_tx_async(sf_dma_channel_t channel, const void *data, size_t size, bool circular,
                         sf_dma_callback_t cb, void *user)
{
    CHECK(channel.token == TX && data == src && size == sizeof(src) && cb);
    return arm(TX, circular, cb, user);
}

sf_err_t sf_dma_rx_async(sf_dma_channel_t channel, void *data, size_t size, bool circular,
                         sf_dma_callback_t cb, void *user)
{
    CHECK(channel.token == RX && data == dst && size == sizeof(dst) && cb);
    return arm(RX, circular, cb, user);
}

sf_err_t sf_dma_start_tx(sf_dma_channel_t channel, const void *data, size_t size)
{
    CHECK(channel.token == TX && data == src && size == sizeof(src));
    return arm(TX, false, NULL, NULL);
}

sf_err_t sf_dma_wait(sf_dma_channel_t channel)
{
    CHECK(channel.token == TX && endpoints[TX].running && (usart.CR3 & USART_CR3_DMAT));
    endpoints[TX].running = false;
    return SF_OK;
}

sf_err_t sf_dma_cancel(sf_dma_channel_t channel)
{
    CHECK(!(usart.CR3 & (channel.token == TX ? USART_CR3_DMAT : USART_CR3_DMAR)));
    CHECK(endpoints[channel.token].leased);
    endpoints[channel.token].running = false;
    return SF_OK;
}

sf_err_t sf_dma_release(sf_dma_channel_t channel)
{
    endpoint_t *ep = &endpoints[channel.token];
    CHECK(ep->leased && !ep->running);
    ep->leased = false;
    return SF_OK;
}

static void emit(unsigned which, sf_dma_event_t event)
{
    endpoint_t *ep = &endpoints[which];
    CHECK(ep->running && ep->callback);
    if (event == SF_DMA_DONE || event == SF_DMA_ERROR) {
        ep->running = false;
    } else {
        CHECK(ep->circular);
    }
    ep->callback(event, ep->user);
}

static void record(sf_dma_event_t event, void *user)
{
    endpoint_t *ep = user;
    CHECK(ep == &endpoints[TX] || ep == &endpoints[RX]);
    CHECK(ep->leased == (event == SF_DMA_HALF || event == SF_DMA_FULL));
    ep->last = event;
    ++ep->count;
}

static void idle(void)
{
    CHECK(!endpoints[TX].leased && !endpoints[RX].leased);
    CHECK(usart.CR1 == CR1 && !usart.CR2 && usart.CR3 == CR3);
    CHECK(!usart.irq_enabled && !usart.irq_pending);
}

static void test_shared_irq(void)
{
    const struct {
        uint32_t *reg;
        uint32_t bit;
    } sources[] = {
        {&usart.CR1, USART_CR1_IDLEIE},  {&usart.CR1, USART_CR1_RXNEIE},
        {&usart.CR1, USART_CR1_TCIE},    {&usart.CR1, USART_CR1_TXEIE},
        {&usart.CR1, USART_CR1_PEIE},    {&usart.CR1, USART_CR1_CMIE},
        {&usart.CR1, USART_CR1_RTOIE},   {&usart.CR1, USART_CR1_EOBIE},
        {&usart.CR2, USART_CR2_LBDIE},   {&usart.CR3, USART_CR3_EIE},
        {&usart.CR3, USART_CR3_CTSIE},   {&usart.CR3, USART_CR3_WUFIE},
        {&usart.CR3, USART_CR3_TCBGTIE},
    };
    usart.irq_priority = 3;
    usart.irq_pending = 1;
    for (size_t i = 0; i < sizeof(sources) / sizeof(sources[0]); ++i) {
        *sources[i].reg |= sources[i].bit;
        CHECK(sf_uart_read_async(uart, dst, sizeof(dst), record, &endpoints[RX]) == SF_ERR_BUSY);
        CHECK(sf_uart_write_async(uart, src, sizeof(src), record, &endpoints[TX]) == SF_ERR_BUSY);
        CHECK(*sources[i].reg & sources[i].bit);
        CHECK(!usart.irq_enabled && usart.irq_pending && usart.irq_priority == 3);
        *sources[i].reg &= ~sources[i].bit;
    }
    usart.irq_enabled = 1;
    CHECK(sf_uart_read_async(uart, dst, sizeof(dst), record, &endpoints[RX]) == SF_ERR_BUSY);
    CHECK(usart.irq_enabled && usart.irq_pending && usart.irq_priority == 3);
    usart.irq_enabled = 0;

    /* Another owner can enable a source while the DMA allocator waits. */
    claim_irq_on_acquire = true;
    CHECK(sf_uart_read_async(uart, dst, sizeof(dst), record, &endpoints[RX]) == SF_ERR_BUSY);
    CHECK((usart.CR1 & USART_CR1_TXEIE) && usart.irq_pending && usart.irq_priority == 3);
    claim_irq_on_acquire = false;
    usart.CR1 = CR1;
    usart.irq_pending = 0;
    idle();
}

static void test_duplex(void)
{
    endpoint_t *tx = &endpoints[TX], *rx = &endpoints[RX];
    size_t n;
    CHECK(sf_uart_read_async(uart, dst, sizeof(dst), record, rx) == SF_OK);
    CHECK(sf_uart_read(uart, dst, sizeof(dst), &n, 0) == SF_ERR_BUSY && n == 0);
    CHECK(sf_uart_write_string(uart, "x", 0) == SF_OK);
    CHECK(sf_uart_write_dma(uart, src, sizeof(src), 0) == SF_OK);
    CHECK(sf_uart_write_async(uart, src, sizeof(src), record, tx) == SF_OK);
    CHECK(usart.irq_enabled && usart.irq_priority == 5);
    CHECK(usart.CR3 == (CR3 | USART_CR3_DMAT | USART_CR3_DMAR | USART_CR3_EIE));
    CHECK(usart.CR1 == (CR1 | USART_CR1_PEIE));
    CHECK(sf_uart_close(uart) == SF_ERR_BUSY);
    CHECK(sf_uart_start_tx_circular(uart, src, sizeof(src), record, tx) == SF_ERR_BUSY);
    CHECK(sf_uart_write(uart, src, sizeof(src), 0) == SF_ERR_BUSY);
    CHECK(sf_uart_write_dma(uart, src, sizeof(src), 0) == SF_ERR_BUSY);
    flags = USART_ISR_TXE;
    emit(TX, SF_DMA_DONE);
    USART1_IRQHandler();
    CHECK(tx->count == 0 && (usart.CR1 & USART_CR1_TCIE) && !(usart.CR3 & USART_CR3_DMAT));
    CHECK(sf_uart_write_string(uart, "x", 0) == SF_ERR_BUSY);
    emit(RX, SF_DMA_DONE);
    CHECK(rx->count == 1 && rx->last == SF_DMA_DONE && usart.irq_enabled);
    CHECK(sf_uart_read(uart, dst, sizeof(dst), &n, 0) == SF_OK && n == 0);
    flags |= USART_ISR_TC;
    USART1_IRQHandler();
    USART1_IRQHandler();
    CHECK(tx->count == 1 && tx->last == SF_DMA_DONE);
    idle();
}

static void test_rings(void)
{
    endpoint_t *tx = &endpoints[TX], *rx = &endpoints[RX];
    CHECK(sf_uart_start_tx_circular(uart, src, sizeof(src), record, tx) == SF_OK);
    CHECK(sf_uart_start_rx_circular(uart, dst, sizeof(dst), record, rx) == SF_OK);
    emit(RX, SF_DMA_HALF);
    emit(TX, SF_DMA_HALF);
    CHECK(rx->last == SF_DMA_HALF && tx->last == SF_DMA_HALF);
    emit(TX, SF_DMA_FULL);
    emit(RX, SF_DMA_FULL);
    CHECK(rx->last == SF_DMA_FULL && tx->last == SF_DMA_FULL);
    unsigned count = rx->count;
    CHECK(sf_uart_stop_rx(uart) == SF_OK && sf_uart_stop_rx(uart) == SF_OK);
    CHECK(rx->count == count && !rx->leased && usart.irq_enabled);
    emit(TX, SF_DMA_ERROR);
    CHECK(tx->last == SF_DMA_ERROR);
    idle();

    /* Cancel after DMA completion but before the pending UART TC interrupt. */
    count = tx->count;
    CHECK(sf_uart_write_async(uart, src, sizeof(src), record, tx) == SF_OK);
    emit(TX, SF_DMA_DONE);
    /* The driver's own TC interrupt may already be enabled when RX starts. */
    CHECK(usart.CR1 & USART_CR1_TCIE);
    CHECK(sf_uart_read_async(uart, dst, sizeof(dst), record, rx) == SF_OK);
    usart.irq_pending = 1;
    CHECK(sf_uart_stop_tx(uart) == SF_OK && sf_uart_stop_tx(uart) == SF_OK);
    USART1_IRQHandler();
    CHECK(tx->count == count && usart.irq_enabled && rx->running);
    CHECK(sf_uart_stop_rx(uart) == SF_OK);
    idle();
}

static void test_errors(void)
{
    endpoint_t *rx = &endpoints[RX];
    unsigned count = rx->count;
    CHECK(sf_uart_read_async(NULL, dst, sizeof(dst), record, rx) == SF_ERR_INVALID_ARG);
    CHECK(sf_uart_read_async(uart, dst, sizeof(dst), NULL, rx) == SF_ERR_INVALID_ARG);
    CHECK(sf_uart_start_rx_circular(uart, dst, 3, record, rx) == SF_ERR_INVALID_ARG);
    CHECK(sf_uart_start_tx_circular(uart, src, 0, record, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_uart_write_async(uart, NULL, sizeof(src), record, NULL) == SF_ERR_INVALID_ARG);
    usart.CR3 |= USART_CR3_DMAR;
    CHECK(sf_uart_read_async(uart, dst, sizeof(dst), record, rx) == SF_ERR_BUSY);
    CHECK(usart.CR3 & USART_CR3_DMAR);
    usart.CR3 = CR3;
    acquire_status = SF_ERR_BUSY;
    CHECK(sf_uart_read_async(uart, dst, sizeof(dst), record, rx) == SF_ERR_BUSY);
    acquire_status = SF_OK;
    start_status = SF_ERR_INVALID_ARG;
    CHECK(sf_uart_read_async(uart, dst, sizeof(dst), record, rx) == SF_ERR_INVALID_ARG);
    start_status = SF_OK;
    CHECK(rx->count == count);
    idle();

    CHECK(sf_uart_start_rx_circular(uart, dst, sizeof(dst), record, rx) == SF_OK);
    flags |= USART_ISR_FE | USART_ISR_ORE | USART_ISR_RXNE;
    USART1_IRQHandler();
    CHECK(usart.ICR == (USART_ISR_FE | USART_ISR_ORE) && !(flags & USART_ISR_RXNE));
    CHECK(rx->count == count + 1 && rx->last == SF_DMA_ERROR);
    idle();

    /* DMA IRQ wins arbitration while the final byte has a pending parity error. */
    flags = USART_ISR_PE;
    CHECK(sf_uart_read_async(uart, dst, sizeof(dst), record, rx) == SF_OK);
    emit(RX, SF_DMA_DONE);
    USART1_IRQHandler();
    CHECK(rx->count == count + 2 && rx->last == SF_DMA_ERROR && usart.ICR == USART_ISR_PE);
    idle();
}

int main(void)
{
    sf_uart_config_t config = {.baud_rate = 1000000, .inherit = true};
    CHECK(sf_uart_open(&sf_uart1, &config, &uart) == SF_OK);
    test_shared_irq();
    test_duplex();
    test_rings();
    test_errors();
    CHECK(sf_uart_close(uart) == SF_OK);
    CHECK(sf_uart_stop_rx(uart) == SF_ERR_INVALID_STATE);
    return 0;
}
