#include "components/spi_master/spi_master.h"
#include "components/dma/dma.h"
#include "ll_spi.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void SPI1_IRQHandler(void);
void SPI2_IRQHandler(void);

static struct fake_spi *active;
static void (*error_irq)(void);
static void (*other_irq)(void);

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            abort();                                                                               \
        }                                                                                          \
    } while (0)

/* Model channel ownership and verify the order of request gating, CS and cleanup. */
enum { RX = 1, TX = 2 };
static unsigned leased, running;
static uint8_t *destination;
static const uint8_t *source;
static size_t length;
static enum { NONE, ACQUIRE_TX, START_RX, START_TX, WAIT_RX, WAIT_TX, RELEASE_RX } fault;

static struct irq {
    sf_dma_callback_t callback;
    void *user;
    bool circular;
} interrupts[3];

sf_err_t sf_dma_acquire(sf_dma_request_t request, sf_dma_channel_t *out)
{
    sf_dma_request_t expected_rx = active == &fake_spi ? SF_DMA_SPI1_RX : SF_DMA_SPI2_RX;
    sf_dma_request_t expected_tx = active == &fake_spi ? SF_DMA_SPI1_TX : SF_DMA_SPI2_TX;
    CHECK(request == expected_rx || request == expected_tx);
    unsigned channel = request == expected_rx ? RX : TX;
    if (channel == TX && fault == ACQUIRE_TX) {
        return SF_ERR_BUSY;
    }
    CHECK(!(leased & channel));
    leased |= channel;
    out->token = channel;
    return SF_OK;
}

sf_err_t sf_dma_release(sf_dma_channel_t channel)
{
    CHECK((leased & channel.token) && !(running & channel.token));
    if (fault == RELEASE_RX && channel.token == RX) {
        return SF_ERR_TIMEOUT;
    }
    leased &= ~channel.token;
    return SF_OK;
}

sf_err_t sf_dma_start_rx(sf_dma_channel_t channel, void *data, size_t size)
{
    CHECK(leased == (RX | TX) && channel.token == RX && !running);
    CHECK(!active->FIFO_CTRL && !active->enabled && active->selected == -1);
    if (fault == START_RX) {
        return SF_ERR_BUSY;
    }
    destination = data;
    length = size;
    running = RX;
    return SF_OK;
}

sf_err_t sf_dma_start_tx(sf_dma_channel_t channel, const void *data, size_t size)
{
    CHECK(channel.token == TX && running == RX && length == size);
    CHECK(!active->FIFO_CTRL && !active->enabled && active->selected == -1);
    if (fault == START_TX) {
        return SF_ERR_INVALID_ARG;
    }
    source = data;
    running |= TX;
    return SF_OK;
}

sf_err_t sf_dma_wait(sf_dma_channel_t channel)
{
    CHECK(active->enabled && (running & channel.token));
    CHECK(active->FIFO_CTRL ==
          (SPI_FIFO_CTRL_TSRE | SPI_FIFO_CTRL_RSRE | SPI_FIFO_CTRL_RXFIFO_AUTO_FULL_CTRL));
    running &= ~channel.token;
    if (channel.token == RX) {
        CHECK(running == TX);
        if (fault == WAIT_RX) {
            return SF_ERR_TIMEOUT;
        }
        memcpy(destination, source, length);
    } else if (fault == WAIT_TX) {
        return SF_ERR_IO;
    }
    return SF_OK;
}

sf_err_t sf_dma_cancel(sf_dma_channel_t channel)
{
    CHECK(!active->FIFO_CTRL);
    running &= ~channel.token;
    interrupts[channel.token] = (struct irq){0};
    return SF_OK;
}

sf_err_t sf_dma_rx_async(sf_dma_channel_t channel, void *data, size_t size, bool circular,
                         sf_dma_callback_t cb, void *user)
{
    sf_err_t status = sf_dma_start_rx(channel, data, size);
    if (status == SF_OK) {
        interrupts[RX] = (struct irq){cb, user, circular};
    }
    return status;
}

sf_err_t sf_dma_tx_async(sf_dma_channel_t channel, const void *data, size_t size, bool circular,
                         sf_dma_callback_t cb, void *user)
{
    CHECK(interrupts[RX].callback && interrupts[RX].circular == circular);
    sf_err_t status = sf_dma_start_tx(channel, data, size);
    if (status == SF_OK) {
        interrupts[TX] = (struct irq){cb, user, circular};
    }
    return status;
}

static void interrupt(unsigned direction, sf_dma_event_t event)
{
    struct irq irq = interrupts[direction];
    CHECK(irq.callback && (running & direction) && active->enabled && active->FIFO_CTRL);
    if (event == SF_DMA_DONE || event == SF_DMA_ERROR) {
        running &= ~direction;
        interrupts[direction] = (struct irq){0};
    }
    if (direction == RX && event != SF_DMA_ERROR) {
        size_t offset = event == SF_DMA_FULL ? length / 2 : 0;
        memcpy(destination + offset, source + offset, irq.circular ? length / 2 : length);
    }
    irq.callback(event, irq.user);
}

static sf_spi_device_t peer;
static uint8_t tx[] = {0, 0xc3, 0xff, 7, 0x40};
static uint8_t rx[sizeof(tx)];
static unsigned notifications;
static sf_dma_event_t last_event;

static void observe(sf_dma_event_t event, void *user)
{
    CHECK(user == &notifications);
    if (event == SF_DMA_DONE || event == SF_DMA_ERROR) {
        CHECK(!active->enabled && !active->FIFO_CTRL && active->selected == -1 && !running);
        CHECK(!active->irq_enabled && !active->irq_pending);
        CHECK(active->INTE == (SPI_INTE_TIM | SPI_INTE_RIM));
    } else {
        CHECK(active->enabled && active->selected == 30 && running == (RX | TX));
        CHECK(active->irq_enabled && active->INTE == SPI_INTE_EBCEI);
    }
    ++notifications;
    last_event = event;
}

static void test_spi_errors(const sf_spi_device_t *device)
{
    const uint32_t faults[] = {SPI_STATUS_ROR, SPI_STATUS_BCE, SPI_STATUS_TUR};
    for (size_t i = 0; i < sizeof(faults) / sizeof(faults[0]); ++i) {
        unsigned prior = notifications;
        active->status |= faults[i];
        active->irq_pending = true;
        CHECK(sf_spi_transfer_async(device, tx, rx, 4, observe, &notifications) == SF_OK);
        CHECK(active->irq_enabled && active->irq_priority == 5 && !active->irq_pending);
        CHECK(active->INTE == SPI_INTE_EBCEI && !(active->status & faults[i]));
        error_irq(); /* Spurious IRQ while healthy. */
        CHECK(notifications == prior && active->selected == 30);
        interrupt(TX, SF_DMA_DONE);
        CHECK(running == RX && active->irq_enabled);

        /* RX lost a byte and will never produce a DMA completion. */
        struct irq late_rx = interrupts[RX];
        active->status |= faults[i];
        active->irq_pending = true;
        other_irq();
        CHECK(notifications == prior);
        error_irq();
        CHECK(notifications == prior + 1 && last_event == SF_DMA_ERROR);
        late_rx.callback(SF_DMA_DONE, late_rx.user);
        error_irq();
        CHECK(notifications == prior + 1);
    }
    unsigned prior = notifications;
    CHECK(sf_spi_start_circular(device, tx, rx, 4, observe, &notifications) == SF_OK);
    active->status |= SPI_STATUS_ROR;
    active->irq_pending = true;
    CHECK(sf_spi_stop(device) == SF_OK);
    CHECK(!active->irq_enabled && !active->irq_pending && !running);
    error_irq();
    CHECK(notifications == prior);
}

static void *try_while_active(void *device)
{
    CHECK(sf_spi_transfer(&peer, tx, rx, 4, 100) == SF_ERR_BUSY);
    CHECK(sf_spi_transfer_async(device, tx, rx, 4, observe, NULL) == SF_ERR_BUSY);
    CHECK(sf_spi_start_circular(&peer, tx, rx, 4, observe, NULL) == SF_ERR_BUSY);
    sf_spi_device_t copy = *(const sf_spi_device_t *)device;
    CHECK(sf_spi_stop(&copy) == SF_ERR_BUSY);
    CHECK(sf_spi_stop(&peer) == SF_ERR_BUSY);
    return NULL;
}

static void test_interrupts(sf_spi_bus_handle_t bus, const sf_spi_device_t *device)
{
    struct fake_cs other_cs = {active, 31};
    peer = (sf_spi_device_t){
        .bus = bus, .cs = {.set = fake_set_cs, .context = &other_cs}, .clock_hz = 2000000};
    CHECK(sf_spi_transfer_async(device, tx, rx, 4, NULL, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_spi_transfer_async(device, tx, tx, 4, observe, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_spi_start_circular(device, tx, rx, 3, observe, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_spi_start_circular(device, tx, rx, 0, observe, NULL) == SF_ERR_INVALID_ARG);
    unsigned assertions = active->assertions;
    fault = START_RX;
    CHECK(sf_spi_transfer_async(device, tx, rx, 4, observe, NULL) == SF_ERR_BUSY);
    fault = START_TX;
    CHECK(sf_spi_start_circular(device, tx, rx, 4, observe, NULL) == SF_ERR_INVALID_ARG);
    CHECK(!running && !notifications && active->assertions == assertions);
    fault = NONE;

    /* Neither channel alone may release CS, even with the other IRQ pending. */
    for (unsigned first = RX; first <= TX; ++first) {
        memset(rx, 0, sizeof(rx));
        CHECK(sf_spi_transfer_async(device, tx, rx, sizeof(tx), observe, &notifications) == SF_OK);
        CHECK(!interrupts[RX].circular);
        interrupt(first, SF_DMA_DONE);
        CHECK(notifications == first - 1 && active->selected == 30);
        interrupt(first == RX ? TX : RX, SF_DMA_DONE);
        CHECK(notifications == first && last_event == SF_DMA_DONE && !memcmp(tx, rx, sizeof(tx)));
        CHECK(sf_spi_stop(device) == SF_OK);
    }

    CHECK(sf_spi_transfer_async(device, tx, rx, 4, observe, &notifications) == SF_OK);
    interrupt(TX, SF_DMA_DONE);
    struct irq pending = interrupts[RX];
    CHECK(sf_spi_stop(device) == SF_OK && !running && active->selected == -1);
    pending.callback(SF_DMA_DONE, pending.user);
    CHECK(notifications == 2);
    CHECK(sf_spi_transfer_async(device, tx, rx, 4, observe, &notifications) == SF_OK);
    interrupt(RX, SF_DMA_ERROR);
    CHECK(notifications == 3 && last_event == SF_DMA_ERROR);
    CHECK(sf_spi_transfer_async(device, tx, rx, 4, observe, &notifications) == SF_OK);
    interrupt(TX, SF_DMA_DONE);
    active->status |= SPI_STATUS_BSY;
    interrupt(RX, SF_DMA_DONE);
    CHECK(notifications == 4 && last_event == SF_DMA_ERROR);

    CHECK(sf_spi_start_circular(device, tx, rx, 4, observe, &notifications) == SF_OK);
    CHECK(interrupts[RX].circular && active->selected == 30);
    other_irq();
    CHECK(active->irq_enabled && running == (RX | TX));
    CHECK(sf_spi_close(bus) == SF_ERR_BUSY);
    pthread_t task;
    CHECK(!pthread_create(&task, NULL, try_while_active, (void *)device));
    CHECK(!pthread_join(task, NULL));
    for (unsigned i = 0; i < 2; ++i) {
        memset(rx, 0, sizeof(rx));
        interrupt(TX, SF_DMA_HALF);
        interrupt(TX, SF_DMA_FULL);
        CHECK(notifications == 4 + 2 * i);
        interrupt(RX, SF_DMA_HALF);
        CHECK(last_event == SF_DMA_HALF && !memcmp(tx, rx, 2) && rx[2] == 0);
        interrupt(RX, SF_DMA_FULL);
        CHECK(last_event == SF_DMA_FULL && !memcmp(tx, rx, 4));
    }
    CHECK(sf_spi_stop(device) == SF_OK && !running && active->selected == -1);
    CHECK(sf_spi_stop(device) == SF_OK && notifications == 8);
    CHECK(sf_spi_start_circular(device, tx, rx, 4, observe, &notifications) == SF_OK);
    interrupt(TX, SF_DMA_ERROR);
    CHECK(notifications == 9 && last_event == SF_DMA_ERROR);
    CHECK(sf_spi_start_circular(device, tx, rx, 4, observe, &notifications) == SF_OK);
    active->status |= SPI_STATUS_ROR;
    interrupt(RX, SF_DMA_HALF);
    CHECK(notifications == 10 && last_event == SF_DMA_ERROR);
    test_spi_errors(device);
    CHECK(sf_spi_transfer(&peer, tx, rx, sizeof(tx), 0) == SF_OK);
}

static void *compete(void *unused)
{
    (void)unused;
    CHECK(sf_spi_transfer(&peer, tx, NULL, 1, 0) == SF_ERR_BUSY);
    CHECK(sf_spi_transfer(&peer, tx, NULL, 1, 1) == SF_ERR_TIMEOUT);
    return NULL;
}

static void contend(void)
{
    active->on_write = NULL;
    pthread_t task;
    CHECK(!pthread_create(&task, NULL, compete, NULL));
    CHECK(!pthread_join(task, NULL));
    CHECK(active->selected == 29 && active->mode == 0 && active->divider == 48);
}

static void exercise(const sf_spi_controller_t *controller)
{
    active = controller == &sf_spi1 ? &fake_spi : &fake_spi2;
    error_irq = controller == &sf_spi1 ? SPI1_IRQHandler : SPI2_IRQHandler;
    other_irq = controller == &sf_spi1 ? SPI2_IRQHandler : SPI1_IRQHandler;
    notifications = 0;
    sf_spi_bus_handle_t bus = NULL;
    sf_spi_bus_config_t cfg = {.loopback = true};
    CHECK(sf_spi_open(NULL, &cfg, &bus) == SF_ERR_INVALID_ARG);
    CHECK(sf_spi_open(controller, &cfg, &bus) == SF_OK);
    CHECK(sf_spi_open(controller, &cfg, &bus) == SF_ERR_BUSY);
    struct fake_cs first = {active, 29}, second = {active, 30};
    sf_spi_device_t dev = {.bus = bus, .clock_hz = 1000000, .cs = {fake_set_cs, &first}};
    CHECK(sf_spi_transfer(&dev, tx, rx, 1, 0) == SF_ERR_INVALID_ARG);
    dev.cs.set = NULL;
    CHECK(sf_spi_transfer(&dev, tx, rx, 1, 0) == SF_ERR_INVALID_ARG);
    dev.cs.context = NULL;
    /* Device copies hold no slots. Each transaction must apply its own mode. */
    sf_spi_device_t devices[8];
    for (unsigned i = 0; i < 8; ++i) {
        devices[i] = dev;
        devices[i].mode = i % 4;
        CHECK(sf_spi_transfer(&devices[i], tx, rx, 1, 0) == SF_OK);
        CHECK(active->mode == i % 4);
    }
    CHECK(sf_spi_close(bus) == SF_OK && !active->cs_writes);
    CHECK(sf_spi_close(bus) == SF_ERR_INVALID_STATE);
    CHECK(sf_spi_transfer(&dev, tx, rx, 1, 1) == SF_ERR_INVALID_STATE);

    cfg = (sf_spi_bus_config_t){0};
    CHECK(sf_spi_open(controller, &cfg, &bus) == SF_OK);
    dev.bus = bus;
    CHECK(sf_spi_transfer(&dev, tx, rx, 1, 0) == SF_ERR_INVALID_ARG);
    dev.cs = (sf_spi_cs_t){.set = fake_set_cs, .context = &first};
    CHECK(sf_spi_transfer_async(&dev, tx, rx, 4, observe, NULL) == SF_ERR_NOT_SUPPORTED);
    peer = (sf_spi_device_t){
        .bus = bus, .cs = {fake_set_cs, &second}, .clock_hz = 12000000, .mode = 3};
    CHECK(sf_spi_transfer(&dev, tx, rx, 0, 1) == SF_ERR_INVALID_ARG);
    CHECK(sf_spi_transfer(&dev, tx, tx + 1, 3, 1) == SF_ERR_INVALID_ARG);
    CHECK(sf_spi_transfer(&dev, tx, NULL, 1, 60001) == SF_ERR_INVALID_ARG);
    active->on_write = contend;
    CHECK(sf_spi_transfer(&dev, tx, rx, sizeof(tx), 0) == SF_OK);
    CHECK(!memcmp(tx, rx, sizeof(tx)) && active->assertions == 1 && active->selected == -1);
    CHECK(sf_spi_transfer(&peer, rx, rx, sizeof(rx), 0) == SF_OK);
    CHECK(active->mode == 3 && active->divider == 4 && active->assertions == 2);
    CHECK(sf_spi_close(bus) == SF_OK);

    cfg.dma = true;
    fault = ACQUIRE_TX;
    CHECK(sf_spi_open(controller, &cfg, &bus) == SF_ERR_BUSY && !leased);
    fault = NONE;
    active->busy = true;
    CHECK(sf_spi_open(controller, &cfg, &bus) == SF_ERR_BUSY && !leased);
    active->busy = false;
    CHECK(sf_spi_open(controller, &cfg, &bus) == SF_OK);
    dev = (sf_spi_device_t){
        .bus = bus, .clock_hz = 12000000, .mode = 3, .cs = {fake_set_cs, &second}};
    CHECK(sf_spi_transfer(&dev, tx, tx, sizeof(tx), 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_spi_transfer(&dev, NULL, rx, 1, 0) == SF_ERR_NOT_SUPPORTED);
    fault = START_TX;
    CHECK(sf_spi_transfer(&dev, tx, rx, sizeof(tx), 0) == SF_ERR_INVALID_ARG);
    CHECK(!running && !active->assertions);
    fault = WAIT_RX;
    CHECK(sf_spi_transfer(&dev, tx, rx, sizeof(tx), 0) == SF_ERR_TIMEOUT);
    CHECK(!running && !active->FIFO_CTRL && active->selected == -1);
    fault = WAIT_TX;
    CHECK(sf_spi_transfer(&dev, tx, rx, sizeof(tx), 0) == SF_ERR_IO);
    CHECK(!running && !active->FIFO_CTRL && active->selected == -1);
    fault = NONE;
    memset(rx, 0, sizeof(rx));
    CHECK(sf_spi_transfer(&dev, tx, rx, sizeof(tx), 0) == SF_OK);
    CHECK(!memcmp(tx, rx, sizeof(tx)) && !running && !active->FIFO_CTRL);
    test_interrupts(bus, &dev);
    fault = RELEASE_RX;
    CHECK(sf_spi_close(bus) == SF_ERR_TIMEOUT && leased == RX);
    CHECK(sf_spi_transfer(&dev, tx, rx, sizeof(tx), 0) == SF_ERR_INVALID_STATE);
    fault = NONE;
    CHECK(sf_spi_close(bus) == SF_OK && !leased);
}

int main(void)
{
    exercise(&sf_spi1);
    exercise(&sf_spi2);
    return 0;
}
