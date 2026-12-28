#include "components/boards/sf32lb57-lcd/runner.h"
#include "components/dma/dma.h"
#include "components/dma_probe/probe.h"
#include "components/log/log.h"
#include "components/runtime/api.h"
#include "components/spi_master/spi_master.h"
#include "components/uart_driver/uart_dma.h"

extern const uint32_t app_dma_channels;
extern const sf_spi_controller_t *const app_spi_test_controller;
extern const sf_spi_bus_config_t app_spi_test_bus;

static uint8_t tx[512], rx[512];

static bool spi_once(const sf_spi_device_t *device)
{
    sf_dma_probe_t done = {0};
    for (size_t i = 0; i < sizeof(rx); ++i) {
        rx[i] = ~tx[i];
    }
    if (sf_spi_transfer_async(device, tx, rx, sizeof(rx), sf_dma_probe_irq, &done) != SF_OK) {
        return false;
    }
    bool ok = sf_dma_probe_wait(&done, 1, 100);
    if (sf_spi_stop(device) != SF_OK || !ok) {
        return false;
    }
    for (size_t i = 0; i < sizeof(rx); ++i) {
        if (rx[i] != tx[i]) {
            return false;
        }
    }
    return true;
}

static bool spi_missed_boundary(const sf_spi_device_t *device)
{
    sf_dma_probe_t fault = {.expect_error = true};
    if (sf_spi_start_circular(device, tx, rx, sizeof(rx), sf_dma_probe_irq, &fault) != SF_OK) {
        return false;
    }
    sf_dma_probe_delay_irqs();
    bool ok = sf_dma_probe_wait(&fault, 1, 100);
    if (!ok) {
        sf_spi_stop(device);
        return false;
    }
    return sf_dma_probe_stopped(&fault);
}

static bool spi_test(void)
{
    sf_spi_bus_handle_t bus;
    if (!app_spi_test_bus.loopback ||
        sf_spi_open(app_spi_test_controller, &app_spi_test_bus, &bus) != SF_OK) {
        return false;
    }
    const sf_spi_device_t device = {.bus = bus, .clock_hz = 1000000};
    for (size_t i = 0; i < sizeof(tx); ++i) {
        tx[i] = (uint8_t)(37 * i + i / 256 + 11);
    }
    bool ok = spi_once(&device);
    if (ok) {
        sf_log_write("SPI1 async 512 bytes OK\n");
        for (size_t i = 0; i < sizeof(rx); ++i) {
            rx[i] = ~tx[i];
        }
        sf_dma_probe_t ring = {
            .half = sizeof(rx) / 2,
            .rx = rx,
            .expected = tx,
            .period = sizeof(tx),
        };
        ok = sf_spi_start_circular(&device, tx, rx, sizeof(rx), sf_dma_probe_irq, &ring) == SF_OK &&
             sf_dma_probe_wait(&ring, 8, 100);
        ok = sf_spi_stop(&device) == SF_OK && ok && sf_dma_probe_stopped(&ring);
        SF_LOGI("spi", "ring IRQs=%u failed=%u", atomic_load(&ring.count),
                (unsigned)atomic_load(&ring.failed));
    }
    /* The same device must work immediately after a circular transfer. */
    ok = ok && spi_once(&device) && spi_missed_boundary(&device) && spi_once(&device);
    if (ok) {
        sf_log_write("SPI1 missed boundary error and recovery OK\n");
    }
    return sf_spi_close(bus) == SF_OK && ok;
}

static bool uart_duplex(sf_uart_handle_t uart)
{
    static char prompt[] = "UART TX IRQ OK\nUART RX READY\n";
    sf_dma_probe_t sent = {.uart_tc = true}, received = {0};
    if (sf_uart_read_async(uart, rx, 64, sf_dma_probe_irq, &received) != SF_OK) {
        return false;
    }
    bool ok =
        sf_uart_write_async(uart, prompt, sizeof(prompt) - 1, sf_dma_probe_irq, &sent) == SF_OK &&
        sf_dma_probe_wait(&sent, 1, 100) && sf_dma_probe_wait(&received, 1, 1500);
    ok = sf_uart_stop_tx(uart) == SF_OK && ok;
    ok = sf_uart_stop_rx(uart) == SF_OK && ok;
    for (unsigned i = 0; i < 64; ++i) {
        if (rx[i] != i) {
            return false;
        }
    }
    return ok;
}

static bool uart_rings(sf_uart_handle_t uart)
{
    for (size_t i = 0; i < sizeof(tx); ++i) {
        tx[i] = (uint8_t)i;
    }
    sf_dma_probe_t received = {.half = 64, .rx = rx, .expected = tx, .period = sizeof(tx)};
    if (sf_uart_start_rx_circular(uart, rx, 128, sf_dma_probe_irq, &received) != SF_OK) {
        return false;
    }
    sf_log_write("UART RING READY\n");
    bool ok = sf_dma_probe_wait(&received, 8, 1500);
    if (sf_uart_stop_rx(uart) != SF_OK || !ok || !sf_dma_probe_stopped(&received) ||
        atomic_load(&received.count) != 8) {
        SF_LOGE("uart", "RX ring IRQs=%u", atomic_load(&received.count));
        return false;
    }
    sf_log_write("UART RX ring 4 wraps / 512 bytes OK\n");
    static char frames[] = "UART RING TX 01\nUART RING TX 02\n"
                           "UART RING TX 03\nUART RING TX 04\n";
    sf_dma_probe_t sent = {.half = (sizeof(frames) - 1) / 2};
    if (sf_uart_start_tx_circular(uart, frames, sizeof(frames) - 1, sf_dma_probe_irq, &sent) !=
        SF_OK) {
        return false;
    }
    ok = sf_dma_probe_wait(&sent, 6, 100);
    if (sf_uart_stop_tx(uart) != SF_OK) {
        return false;
    }
    sf_log_write("\n");
    SF_LOGI("uart", "TX ring IRQs=%u", atomic_load(&sent.count));
    return ok && sf_dma_probe_stopped(&sent);
}

int sf_app_main(void)
{
    /* Fault injection masks only the two channels granted to this test. */
    if (app_dma_channels != ((1u << 0) | (1u << 4))) {
        return 1;
    }
    if (sf_dma_init(app_dma_channels) != SF_OK || !spi_test()) {
        sf_log_write("SPI1 async failed\n");
        return 1;
    }
    sf_log_write("SPI1 ring and restart OK\n");
    sf_uart_handle_t uart = sf32lb57_lcd_runner_console();
    if (!uart_duplex(uart)) {
        sf_log_write("UART duplex failed\n");
        return 1;
    }
    sf_log_write("UART duplex IRQ OK\n");
    return uart_rings(uart) ? 0 : 1;
}
