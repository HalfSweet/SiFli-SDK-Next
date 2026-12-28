/* Exercise the portable API and the complete SF57 controller loops on the host. */
#include "components/uart_driver/uart_driver.h"
#include "ll_usart.h"
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

USART_TypeDef usart = {.CR1 = 0x1000000d};
static sf_uart_handle_t uart;
static uint32_t flags = USART_ISR_TXE | USART_ISR_TC;
static const uint8_t rx[] = {0x00, 0xff, 0x02, 0x03};
static uint8_t tx[16];
static size_t sent, consumed;
static bool contention_ok;

uint32_t ll_usart_get_isr(USART_TypeDef *port)
{
    (void)port;
    /* The third byte has a framing error. The fourth must remain readable. */
    return flags | (consumed < sizeof(rx) ? USART_ISR_RXNE : 0) |
           (consumed == 2 ? USART_ISR_FE : 0);
}

uint8_t ll_usart_receive_data8(USART_TypeDef *port)
{
    (void)port;
    return rx[consumed++];
}

static void *compete(void *unused)
{
    (void)unused;
    contention_ok = sf_uart_write_string(uart, "x", 0) == SF_ERR_BUSY &&
                    sf_uart_write_string(uart, "y", 1) == SF_ERR_TIMEOUT;
    return NULL;
}

void ll_usart_transmit_data8(USART_TypeDef *port, uint8_t value)
{
    (void)port;
    if (sent < sizeof(tx)) {
        tx[sent++] = value;
    }
    if (sent == 1) {
        /* Force the other writer to try both modes in the middle of a packet. */
        pthread_t writer;
        if (pthread_create(&writer, NULL, compete, NULL) == 0) {
            pthread_join(writer, NULL);
        }
    }
}

int main(void)
{
    sf_uart_config_t config = {.baud_rate = 1000000, .inherit = true};
    CHECK(sf_uart_open(NULL, &config, &uart) == SF_ERR_INVALID_ARG);
    CHECK(sf_uart_open(&sf_uart1, NULL, &uart) == SF_ERR_INVALID_ARG);
    config.baud_rate = 1;
    CHECK(sf_uart_open(&sf_uart1, &config, &uart) == SF_ERR_NOT_SUPPORTED);
    config.baud_rate = 1000000;
    CHECK(sf_uart_open(&sf_uart1, &config, &uart) == SF_ERR_INVALID_STATE);
    usart.BRR = 48;
    CHECK(sf_uart_open(&sf_uart1, &config, &uart) == SF_OK);
    CHECK(sf_uart_open(&sf_uart1, &config, &uart) == SF_ERR_BUSY);
    CHECK(sf_uart_write(uart, rx, sizeof(rx), 60001) == SF_ERR_INVALID_ARG);
    CHECK(sf_uart_write(uart, rx, sizeof(rx), 0) == SF_OK);
    CHECK(contention_ok && sent == sizeof(rx) && memcmp(tx, rx, sent) == 0);

    flags = 0;
    CHECK(sf_uart_write_string(uart, "x", 0) == SF_ERR_TIMEOUT);
    flags = USART_ISR_TXE;
    CHECK(sf_uart_write_string(uart, "z", 0) == SF_ERR_TIMEOUT);
    flags |= USART_ISR_TC;
    CHECK(sf_uart_write_string(uart, "ok", 0) == SF_OK);
    CHECK(sent == sizeof(rx) + 3 && memcmp(tx + sizeof(rx), "zok", 3) == 0);

    uint8_t data[4];
    size_t n;
    CHECK(sf_uart_read(uart, data, 1, &n, 0) == SF_OK && n == 1 && data[0] == 0);
    CHECK(sf_uart_read(uart, data, sizeof(data), &n, 0) == SF_ERR_IO);
    CHECK(n == 1 && data[0] == 0xff && usart.ICR == USART_ISR_FE);
    CHECK(sf_uart_read(uart, data, sizeof(data), &n, 0) == SF_OK && n == 1 && data[0] == 3);
    CHECK(sf_uart_read(uart, data, sizeof(data), &n, 0) == SF_OK && n == 0);
    CHECK(sf_uart_close(uart) == SF_OK);
    CHECK(sf_uart_write_string(uart, "x", 0) == SF_ERR_INVALID_STATE);
    CHECK(sf_uart_open(&sf_uart1, &config, &uart) == SF_OK);
    CHECK(sf_uart_close(uart) == SF_OK);
    CHECK(usart.CR1 == 0x1000000d && usart.BRR == 48);
    return 0;
}
