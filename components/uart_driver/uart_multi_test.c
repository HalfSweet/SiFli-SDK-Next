/* Run six simultaneous DMA streams. A USART IRQ must affect only its own pair. */
#include "components/uart_driver/uart_dma.h"
#include "components/dma/dma.h"
#include "ll_usart.h"
#include "components/clock/gate.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            abort();                                                                               \
        }                                                                                          \
    } while (0)

void USART1_IRQHandler(void);
void USART2_IRQHandler(void);
void USART3_IRQHandler(void);

extern uint64_t fake_gates;
USART_TypeDef usart;
static USART_TypeDef *const ports[] = {&usart, &usart2, &usart3};
static const sf_dma_request_t requests[] = {
    SF_DMA_UART1_TX, SF_DMA_UART1_RX, SF_DMA_UART2_TX,
    SF_DMA_UART2_RX, SF_DMA_UART3_TX, SF_DMA_UART3_RX,
};
static uint8_t buffers[6][4];
static bool rx2_fault;
static struct {
    bool held;
    sf_dma_callback_t callback;
    void *user;
    sf_dma_event_t event;
    unsigned count;
} channels[6];

uint32_t ll_usart_get_isr(USART_TypeDef *port)
{
    return USART_ISR_TXE | USART_ISR_TC | (port == &usart2 && rx2_fault ? USART_ISR_FE : 0);
}

void ll_usart_transmit_data8(USART_TypeDef *port, uint8_t value)
{
    (void)port;
    (void)value;
    abort();
}

uint8_t ll_usart_receive_data8(USART_TypeDef *port)
{
    (void)port;
    abort();
}

sf_err_t sf_dma_acquire(sf_dma_request_t request, sf_dma_channel_t *out)
{
    for (unsigned i = 0; i < 6; ++i) {
        if (requests[i] == request) {
            CHECK(!channels[i].held);
            channels[i].held = true;
            out->token = i + 1;
            return SF_OK;
        }
    }
    abort();
}

static sf_err_t arm(sf_dma_channel_t channel, const void *data, size_t size, bool rx,
                    sf_dma_callback_t callback, void *user)
{
    unsigned i = channel.token - 1;
    CHECK(i < 6 && channels[i].held && (i % 2) == rx);
    CHECK(data == buffers[i] && size == sizeof(buffers[i]));
    CHECK(!(ports[i / 2]->CR3 & (rx ? USART_CR3_DMAR : USART_CR3_DMAT)));
    channels[i].callback = callback;
    channels[i].user = user;
    return SF_OK;
}

sf_err_t sf_dma_tx_async(sf_dma_channel_t ch, const void *data, size_t size, bool circular,
                         sf_dma_callback_t cb, void *user)
{
    CHECK(!circular && cb);
    return arm(ch, data, size, false, cb, user);
}

sf_err_t sf_dma_rx_async(sf_dma_channel_t ch, void *data, size_t size, bool circular,
                         sf_dma_callback_t cb, void *user)
{
    CHECK(circular && cb);
    return arm(ch, data, size, true, cb, user);
}

sf_err_t sf_dma_start_tx(sf_dma_channel_t ch, const void *data, size_t size)
{
    return arm(ch, data, size, false, NULL, NULL);
}

sf_err_t sf_dma_wait(sf_dma_channel_t channel)
{
    CHECK(ports[(channel.token - 1) / 2]->CR3 & USART_CR3_DMAT);
    return SF_OK;
}

sf_err_t sf_dma_cancel(sf_dma_channel_t channel)
{
    unsigned i = channel.token - 1;
    CHECK(!(ports[i / 2]->CR3 & (i % 2 ? USART_CR3_DMAR : USART_CR3_DMAT)));
    channels[i].callback = NULL;
    return SF_OK;
}

sf_err_t sf_dma_release(sf_dma_channel_t channel)
{
    unsigned i = channel.token - 1;
    CHECK(channels[i].held && !channels[i].callback);
    channels[i].held = false;
    return SF_OK;
}

static void record(sf_dma_event_t event, void *user)
{
    for (unsigned i = 0; i < 6; ++i) {
        if (user == &channels[i]) {
            channels[i].event = event;
            ++channels[i].count;
            return;
        }
    }
    abort();
}

static void test_inherit_busy(void)
{
    const sf_uart_config_t config = {.baud_rate = 1000000, .inherit = true};
    const USART_TypeDef owners[] = {
        {.CR3 = USART_CR3_DMAR},  {.CR3 = USART_CR3_DMAT}, {.CR1 = USART_CR1_RXNEIE},
        {.CR2 = USART_CR2_LBDIE}, {.CR3 = USART_CR3_EIE},  {.irq_enabled = 1},
    };
    sf_uart_handle_t uart = NULL;
    for (size_t i = 0; i < sizeof(owners) / sizeof(owners[0]); ++i) {
        usart = owners[i];
        usart.CR1 |= USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | LL_USART_DATAWIDTH_8B;
        usart.BRR = 48;
        usart.irq_pending = 1;
        usart.irq_priority = 3;
        USART_TypeDef saved = usart;
        CHECK(sf_uart_open(&sf_uart1, &config, &uart) == SF_ERR_BUSY);
        CHECK(!uart && memcmp(&usart, &saved, sizeof(usart)) == 0);
    }
    usart = (USART_TypeDef){0};
}

int main(void)
{
    test_inherit_busy();
    const sf_uart_controller_t *controllers[] = {&sf_uart1, &sf_uart2, &sf_uart3};
    sf_uart_handle_t handles[3];
    const sf_uart_config_t config = {.baud_rate = 115200};
    for (unsigned i = 0; i < 3; ++i) {
        CHECK(sf_uart_open(controllers[i], &config, &handles[i]) == SF_OK);
        unsigned tx = i * 2, rx = tx + 1;
        CHECK(sf_uart_write_dma(handles[i], buffers[tx], 4, 0) == SF_OK);
        CHECK(sf_uart_start_rx_circular(handles[i], buffers[rx], 4, record, &channels[rx]) ==
              SF_OK);
        CHECK(sf_uart_write_async(handles[i], buffers[tx], 4, record, &channels[tx]) == SF_OK);
        CHECK(ports[i]->irq_enabled && ports[i]->irq_priority == 5);
    }
    CHECK(fake_gates == (1ULL << SF_GATE_USART1 | 1ULL << SF_GATE_USART2 | 1ULL << SF_GATE_USART3));
    for (unsigned i = 0; i < 6; ++i) {
        CHECK(channels[i].held && channels[i].callback);
        channels[i].callback(i % 2 ? SF_DMA_HALF : SF_DMA_DONE, channels[i].user);
        CHECK(channels[i].count == i % 2);
    }

    /* Complete the second TX and fault its RX. The first and third TC interrupts
     * are also pending and must wait for their own handlers. */
    rx2_fault = true;
    USART2_IRQHandler();
    CHECK(channels[2].count == 1 && channels[2].event == SF_DMA_DONE);
    CHECK(channels[3].count == 2 && channels[3].event == SF_DMA_ERROR);
    CHECK(!usart2.irq_enabled && usart2.ICR == USART_ISR_FE);
    CHECK(!channels[0].count && !channels[4].count);
    CHECK(usart.irq_enabled && usart3.irq_enabled);
    CHECK(sf_uart_close(handles[1]) == SF_OK);
    CHECK(fake_gates == (1ULL << SF_GATE_USART1 | 1ULL << SF_GATE_USART3));

    CHECK(sf_uart_stop_tx(handles[0]) == SF_OK);
    USART1_IRQHandler();
    CHECK(!channels[0].count && !channels[0].held && usart.irq_enabled);
    USART3_IRQHandler();
    CHECK(channels[4].count == 1 && channels[4].event == SF_DMA_DONE);
    CHECK(sf_uart_close(handles[2]) == SF_ERR_BUSY);
    for (unsigned i = 0; i < 3; i += 2) {
        unsigned rx = 2 * i + 1;
        channels[rx].callback(SF_DMA_FULL, channels[rx].user);
        CHECK(channels[rx].count == 2 && channels[rx].event == SF_DMA_FULL);
        CHECK(sf_uart_stop_rx(handles[i]) == SF_OK);
        CHECK(!ports[i]->irq_enabled && !channels[rx].held);
        CHECK(sf_uart_close(handles[i]) == SF_OK);
    }
    CHECK(!fake_gates);
    return 0;
}
