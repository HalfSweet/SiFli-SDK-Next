/* Exercise the real UART lock and request gate against a controllable DMA lease. */
#include "components/uart_driver/uart_dma.h"
#include "components/dma/dma.h"
#include "ll_usart.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            exit(EXIT_FAILURE);                                                                    \
        }                                                                                          \
    } while (0)

enum { SAVED_CR3 = USART_CR3_DMAR | USART_CR3_EIE, TOKEN = 17 };
USART_TypeDef usart = {.CR1 = 0x1000000d, .BRR = 48};
static sf_uart_handle_t uart;
static const uint8_t data[] = {0, 0xff, 0x55};
static sf_err_t acquire_result, start_result, wait_result, release_result;
static bool leased, armed, stuck;
static unsigned acquisitions, polls;

sf_err_t sf_dma_acquire(sf_dma_request_t request, sf_dma_channel_t *out)
{
    CHECK(!leased && request == SF_DMA_UART1_TX);
    CHECK(usart.CR3 == SAVED_CR3);
    ++acquisitions;
    if (acquire_result == SF_OK) {
        leased = true;
        out->token = TOKEN;
    }
    return acquire_result;
}

sf_err_t sf_dma_start_tx(sf_dma_channel_t channel, const void *src, size_t size)
{
    CHECK(leased && channel.token == TOKEN && src == data && size == sizeof(data));
    CHECK(usart.CR3 == SAVED_CR3);
    armed = start_result == SF_OK;
    polls = 0;
    usart.ICR = 0;
    return start_result;
}

sf_err_t sf_dma_wait(sf_dma_channel_t channel)
{
    CHECK(armed && channel.token == TOKEN);
    CHECK(usart.CR3 == (SAVED_CR3 | USART_CR3_DMAT));
    CHECK(usart.ICR == USART_ICR_TCCF);
    CHECK(sf_uart_write_string(uart, "other writer", 0) == SF_ERR_BUSY);
    armed = false;
    return wait_result;
}

sf_err_t sf_dma_release(sf_dma_channel_t channel)
{
    CHECK(leased && !armed && channel.token == TOKEN);
    CHECK(usart.CR3 == SAVED_CR3);
    CHECK((start_result == SF_OK) == (polls > 0));
    leased = false;
    return release_result;
}

uint32_t ll_usart_get_isr(USART_TypeDef *port)
{
    CHECK(port->CR3 == SAVED_CR3);
    ++polls;
    return USART_ISR_TXE | (!stuck && polls >= 3 ? USART_ISR_TC : 0);
}

void ll_usart_transmit_data8(USART_TypeDef *port, uint8_t value)
{
    CHECK(port == &usart && value == 'x');
    CHECK(sf_uart_write_dma(uart, data, sizeof(data), 0) == SF_ERR_BUSY);
}

uint8_t ll_usart_receive_data8(USART_TypeDef *port)
{
    (void)port;
    abort();
}

static void send(sf_err_t expected)
{
    CHECK(sf_uart_write_dma(uart, data, sizeof(data), 0) == expected);
    CHECK(!leased && !armed && usart.CR3 == SAVED_CR3);
}

int main(void)
{
    sf_uart_config_t config = {.baud_rate = 1000000, .inherit = true};
    CHECK(sf_uart_open(&sf_uart1, &config, &uart) == SF_OK);
    /* Model the same handle arming a concurrent RX after taking ownership. */
    usart.CR3 = SAVED_CR3;
    CHECK(sf_uart_write_dma(NULL, data, sizeof(data), 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_uart_write_dma(uart, NULL, sizeof(data), 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_uart_write_dma(uart, data, 0, 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_uart_write_dma(uart, data, SF_DMA_MAX_SIZE + 1, 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_uart_write_dma(uart, data, sizeof(data), 60001) == SF_ERR_INVALID_ARG);
    CHECK(sf_uart_write_string(uart, "x", 0) == SF_OK);

    /* Leave a pre-existing DMA producer untouched. */
    usart.CR3 |= USART_CR3_DMAT;
    CHECK(sf_uart_write_dma(uart, data, sizeof(data), 0) == SF_ERR_BUSY);
    CHECK(usart.CR3 == (SAVED_CR3 | USART_CR3_DMAT) && acquisitions == 0);
    usart.CR3 = SAVED_CR3;

    acquire_result = SF_ERR_BUSY;
    send(SF_ERR_BUSY);
    acquire_result = SF_OK;
    start_result = SF_ERR_INVALID_ARG;
    send(SF_ERR_INVALID_ARG);
    start_result = SF_OK;
    wait_result = SF_ERR_TIMEOUT;
    send(SF_ERR_TIMEOUT);
    wait_result = SF_ERR_IO;
    stuck = true;
    send(SF_ERR_IO);
    wait_result = SF_OK;
    send(SF_ERR_TIMEOUT);
    stuck = false;
    release_result = SF_ERR_TIMEOUT;
    send(SF_ERR_TIMEOUT);
    release_result = SF_OK;
    send(SF_OK);
    CHECK(polls == 3);
    usart.CR3 = 0;
    CHECK(sf_uart_close(uart) == SF_OK);
    CHECK(sf_uart_write_dma(uart, data, sizeof(data), 0) == SF_ERR_INVALID_STATE);
    return 0;
}
