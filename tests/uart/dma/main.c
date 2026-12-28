/* SF52 USART3 one-shot TX and circular RX on two DMA channels. */
#include "components/cmsis/cm33.h"
#include "components/dma/dma.h"
#include "components/runtime/api.h"
#include "components/uart_driver/uart_dma.h"

extern const uint32_t app_dma_channels;

static uint8_t rx[4], tx[] = {0x55, 0, 0xaa};
static volatile unsigned events;
static volatile bool failed;

static void progress(sf_dma_event_t event, void *buffer)
{
    unsigned vector = __get_IPSR();
    if (buffer == tx) {
        /* DMA completion only arms TCIE. The final stop bit belongs to USART3. */
        failed |= events != 1 || event != SF_DMA_DONE || vector != 16 + USART3_IRQn;
    } else {
        failed |= buffer != rx || vector != 16 + DMAC1_CH1_IRQn;
        if (events == 0) {
            failed |= event != SF_DMA_HALF || rx[0] != 1 || rx[1] != 2;
        } else {
            failed |= events != 2 || event != SF_DMA_FULL || rx[2] != 3 || rx[3] != 4;
        }
    }
    ++events;
}

int sf_app_main(void)
{
    sf_uart_handle_t uart;
    const sf_uart_config_t config = {.baud_rate = 1000000};
    if (sf_dma_init(app_dma_channels) != SF_OK ||
        sf_uart_open(&sf_uart3, &config, &uart) != SF_OK) {
        return __LINE__;
    }
    if (sf_uart_start_rx_circular(uart, rx, sizeof(rx), progress, rx) != SF_OK ||
        sf_uart_write_async(uart, tx, sizeof(tx), progress, tx) != SF_OK) {
        return __LINE__;
    }
    while (events < 3 && !failed) {
        __WFI();
    }
    if (failed || events != 3 || sf_uart_stop_rx(uart) != SF_OK || sf_uart_close(uart) != SF_OK) {
        return __LINE__;
    }
    return 0;
}
