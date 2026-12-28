#include "components/cmsis/cm33.h"
#include "components/dma/dma.h"
#include "components/runtime/api.h"
#include "components/spi_master/spi_master.h"

#include <stdatomic.h>
#include <string.h>

extern const uint32_t app_dma_channels;
extern const sf_spi_controller_t *const app_spi_first_controller;
extern const sf_spi_controller_t *const app_spi_second_controller;
extern const sf_spi_bus_config_t app_spi_first_bus;
extern const sf_spi_bus_config_t app_spi_second_bus;
extern const sf_spi_device_t app_spi_slow_device;
extern const sf_spi_device_t app_spi_fast_device;

static bool exchange(const sf_spi_device_t *dev, uint8_t command)
{
    uint8_t rx[2];
    uint8_t tx[2] = {command, (uint8_t)~command};
    return sf_spi_transfer(dev, tx, rx, sizeof(tx), 0) == SF_OK && rx[0] == tx[0] && rx[1] == tx[1];
}

static const uint8_t tx[] = {0x52, 0x57, 0x31, 0xaf};
static uint8_t rx[sizeof(tx)];
static atomic_uint count;

static void completed(sf_dma_event_t event, void *user)
{
    bool ring = user != NULL;
    unsigned n = atomic_load(&count);
    sf_dma_event_t expected = ring ? (n % 2 ? SF_DMA_FULL : SF_DMA_HALF) : SF_DMA_DONE;
    size_t length = ring ? sizeof(tx) / 2 : sizeof(tx);
    size_t offset = ring && n % 2 ? length : 0;
    if (n == UINT32_MAX || event != expected || __get_IPSR() != 16 + DMAC1_CH1_IRQn ||
        memcmp(tx + offset, rx + offset, length)) {
        atomic_store(&count, UINT32_MAX);
    } else {
        atomic_store(&count, n + 1);
    }
}

static bool asynchronous(const sf_spi_device_t *device, bool ring)
{
    memset(rx, 0, sizeof(rx));
    atomic_store(&count, 0);
    sf_err_t status = ring ? sf_spi_start_circular(device, tx, rx, sizeof(rx), completed, rx)
                           : sf_spi_transfer_async(device, tx, rx, sizeof(rx), completed, NULL);
    if (status != SF_OK) {
        return false;
    }
    unsigned expected = ring ? 4 : 1;
    for (unsigned i = 0; i < 1000 && atomic_load(&count) < expected; ++i) {
    }
    return sf_spi_stop(device) == SF_OK && atomic_load(&count) == expected;
}

static bool exercise_dma(const sf_spi_controller_t *controller, sf_spi_device_t device)
{
    const sf_spi_bus_config_t config = {.loopback = true, .dma = true};
    if (sf_spi_open(controller, &config, &device.bus) != SF_OK) {
        return false;
    }
    bool ok =
        exchange(&device, 0x41) && asynchronous(&device, false) && asynchronous(&device, true);
    return sf_spi_close(device.bus) == SF_OK && ok;
}

int sf_app_main(void)
{
    sf_spi_device_t slow = app_spi_slow_device;
    sf_spi_device_t fast = app_spi_fast_device;
    if (sf_spi_open(app_spi_first_controller, &app_spi_first_bus, &slow.bus) != SF_OK) {
        return 1;
    }
    if (sf_spi_open(app_spi_second_controller, &app_spi_second_bus, &fast.bus) != SF_OK) {
        sf_spi_close(slow.bus);
        return 2;
    }
    bool ok = exchange(&slow, 0x57) && exchange(&fast, 0x52);
    ok = sf_spi_close(slow.bus) == SF_OK && ok;
    ok = ok && exchange(&fast, 0xa5);
    if (sf_spi_close(fast.bus) != SF_OK || !ok) {
        return 3;
    }
    if (sf_dma_init(app_dma_channels) != SF_OK ||
        !exercise_dma(app_spi_first_controller, app_spi_slow_device)) {
        return 4;
    }
    return exercise_dma(app_spi_second_controller, app_spi_fast_device) ? 0 : 5;
}
