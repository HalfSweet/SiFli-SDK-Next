#include "components/boards/sf32lb57-lcd/runner.h"
#include "components/boards/sf32lb57-lcd/spi.h"
#include "components/dma/dma.h"
#include "components/log/log.h"
#include "components/runtime/api.h"
#include "components/spi_master/spi_master.h"
#include "components/uart_driver/uart_dma.h"

extern const uint32_t app_dma_channels;
extern const sf_spi_controller_t *const app_spi_test_controller;
extern const sf_spi_bus_config_t app_spi_test_bus;
static uint8_t tx[1025], rx[1025];

static sf_err_t exercise(const sf_spi_device_t *device, unsigned mode)
{
    const size_t sizes[] = {1, 7, 16, 257, sizeof(tx)};
    for (unsigned frame = 0; frame < sizeof(sizes) / sizeof(sizes[0]); ++frame) {
        size_t size = sizes[frame];
        for (size_t i = 0; i < size; ++i) {
            tx[i] = (uint8_t)(i * 37 + frame * 17 + mode + 0xa5);
            rx[i] = (uint8_t)~tx[i];
        }
        sf_err_t err = sf_spi_transfer(device, tx, rx, size, 50);
        if (err != SF_OK) {
            SF_LOGE("spi", "mode=%u size=%zu error=%d", mode, size, (int)err);
            return err;
        }
        for (size_t i = 0; i < size; ++i) {
            if (tx[i] != rx[i]) {
                SF_LOGE("spi", "mode=%u byte=%zu sent=%02x received=%02x", mode, i, (unsigned)tx[i],
                        (unsigned)rx[i]);
                return SF_ERR_IO;
            }
        }
    }
    return SF_OK;
}

static sf_err_t check_bus(bool dma)
{
    sf_spi_bus_config_t config = app_spi_test_bus;
    config.dma = dma;
    sf_spi_bus_handle_t bus;
    if (!config.loopback && app_spi_test_controller != &sf_spi1) {
        return SF_ERR_NOT_SUPPORTED; /* The SF32LB57-LCD external helper wires SPI1. */
    }
    sf_err_t result = sf_spi_open(app_spi_test_controller, &config, &bus);
    if (result != SF_OK) {
        SF_LOGE("spi", "open error=%d", (int)result);
        return result;
    }
    /* Keep the callback context alive even if teardown fails. */
    static sf32lb57_lcd_spi_cs_t cs;
    static sf32lb57_lcd_spi_pins_t pins;
    sf_spi_device_t device = {.bus = bus, .clock_hz = 1000000};
    if (!config.loopback) {
        result = sf32lb57_lcd_spi_cs_open(&cs, SF_PA29, &device.cs);
        if (result == SF_OK) {
            result = sf32lb57_lcd_spi_pins_open(&pins);
        }
    }
    for (unsigned mode = 0; mode < 4 && result == SF_OK; ++mode) {
        device.mode = mode;
        result = exercise(&device, mode);
    }
    sf_err_t closed = sf_spi_close(bus);
    if (closed != SF_OK) {
        return closed;
    }
    if (!config.loopback) {
        closed = sf32lb57_lcd_spi_pins_close(&pins);
        if (closed == SF_OK) {
            closed = sf32lb57_lcd_spi_cs_close(&cs);
        }
        if (closed != SF_OK) {
            return closed;
        }
    }
    if (result == SF_OK) {
        SF_LOGI("spi", "%s loopback passed modes 0-3, 20 frames", dma ? "DMA" : "Polling");
    }
    return result;
}

int sf_app_main(void)
{
    if (sf_dma_init(app_dma_channels) != SF_OK || check_bus(false) != SF_OK ||
        check_bus(true) != SF_OK) {
        return 1;
    }
    /* The SPI bus returned both channels to the pool. */
    sf_dma_channel_t held;
    if (sf_dma_acquire(SF_DMA_MEMORY, &held) != SF_OK) {
        return 1;
    }
    rx[0] = (uint8_t)~tx[0];
    sf_err_t copied = sf_dma_copy(rx, tx, sizeof(tx));
    if (sf_dma_release(held) != SF_OK || copied != SF_OK || rx[0] != tx[0]) {
        return 1;
    }
    /* Reassign a former SPI channel to the console, then let the BSP print
     * its normal completion marker through the same UART using polling. */
    static char message[] = "USART1 DMA TX PASS after SPI1 release\n";
    return sf_uart_write_dma(sf32lb57_lcd_runner_console(), message, sizeof(message) - 1, 50) ==
                   SF_OK
               ? 0
               : 1;
}
