/* The fake hardware observes one complete transaction under the controller lock. */
#include "components/i2c_master/i2c_master.h"
#include "components/i2c/i2c.h"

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

struct sf_i2c_hw {
    uint8_t number;
};
const sf_i2c_hw_t sf_i2c_hw1 = {1}, sf_i2c_hw2 = {2}, sf_i2c_hw3 = {3}, sf_i2c_hw4 = {4};
static unsigned opens, closes;
static uint32_t rate[4];
static sf_err_t injected;
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static bool entered, resume;

sf_err_t sf_i2c_hw_open(const sf_i2c_hw_t *hw, uint32_t clock_hz)
{
    if (clock_hz != 100000 && clock_hz != 400000) {
        return SF_ERR_NOT_SUPPORTED;
    }
    rate[hw->number - 1] = clock_hz;
    ++opens;
    return SF_OK;
}

void sf_i2c_hw_close(const sf_i2c_hw_t *hw)
{
    rate[hw->number - 1] = 0;
    ++closes;
}

sf_err_t sf_i2c_hw_transfer(const sf_i2c_hw_t *hw, uint32_t clock_hz, uint8_t address,
                            const uint8_t *tx, size_t tx_size, uint8_t *rx, size_t rx_size)
{
    if (clock_hz != 100000 && clock_hz != 400000) {
        return SF_ERR_NOT_SUPPORTED;
    }
    rate[hw->number - 1] = clock_hz;
    if (injected != SF_OK) {
        return injected;
    }
    if (hw->number == 1 && address == 0x20 && tx_size == 1 && tx[0] == 0xff) {
        pthread_mutex_lock(&gate);
        entered = true;
        pthread_cond_signal(&changed);
        while (!resume) {
            pthread_cond_wait(&changed, &gate);
        }
        pthread_mutex_unlock(&gate);
        return SF_OK;
    }
    if (tx_size == 2 && rx_size == 0) {
        return tx[0] == 0x10 && tx[1] == 0x55 ? SF_OK : SF_ERR_IO;
    }
    if (tx_size == 1 && rx_size == 1 && tx[0] == 0x10) {
        rx[0] = 0x55;
        return SF_OK;
    }
    if (tx_size && (tx_size != 3 || memcmp(tx, "\x00\x10\x80", 3))) {
        return SF_ERR_IO;
    }
    if (rx_size) {
        if (rx_size != 3) {
            return SF_ERR_IO;
        }
        rx[0] = hw->number;
        rx[1] = address;
        rx[2] = tx_size;
    }
    return SF_OK;
}

/* Deterministically place the simulated IRQ at either task-level boundary:
 * before submit returns or just before cancel masks the hardware vector. */
static enum { IMMEDIATE, PENDING, BEFORE_CANCEL } timing;
static sf_i2c_hw_done_t pending;
static void *pending_context;

sf_err_t sf_i2c_hw_transfer_async(const sf_i2c_hw_t *hw, uint32_t clock_hz, uint8_t address,
                                  const uint8_t *tx, size_t tx_size, uint8_t *rx, size_t rx_size,
                                  sf_i2c_hw_done_t done, void *context)
{
    sf_err_t result = sf_i2c_hw_transfer(hw, clock_hz, address, tx, tx_size, rx, rx_size);
    if (result != SF_OK) {
        return result;
    }
    if (timing == IMMEDIATE) {
        done(context, SF_OK);
    } else {
        pending = done;
        pending_context = context;
    }
    return SF_OK;
}

void sf_i2c_hw_cancel(const sf_i2c_hw_t *hw)
{
    (void)hw;
    if (timing == BEFORE_CANCEL && pending) {
        pending(pending_context, SF_ERR_IO);
    }
    pending = NULL;
}

size_t sf_i2c_hw_remaining(const sf_i2c_hw_t *hw)
{
    (void)hw;
    return 0;
}

typedef struct {
    unsigned calls;
    sf_err_t result;
} completion_t;

static void completed(void *context, sf_err_t result)
{
    completion_t *completion = context;
    ++completion->calls;
    completion->result = result;
}

static int check_async(sf_i2c_bus_handle_t bus)
{
    const sf_i2c_device_t device = {.bus = bus, .address = 0x44};
    completion_t completion = {0};
    uint8_t rx[3];
    timing = IMMEDIATE;
    CHECK(sf_i2c_read_async(&device, rx, 3, completed, &completion) == SF_OK);
    CHECK(completion.calls == 1 && completion.result == SF_OK && rx[1] == 0x44);
    CHECK(sf_i2c_read(&device, rx, 3, 0) == SF_OK);
    timing = BEFORE_CANCEL;
    CHECK(sf_i2c_read_async(&device, rx, 3, completed, &completion) == SF_OK);
    CHECK(sf_i2c_cancel(bus) == SF_OK && !pending);
    CHECK(completion.calls == 2 && completion.result == SF_ERR_IO);
    timing = PENDING;
    CHECK(sf_i2c_read_async(&device, rx, 3, completed, &completion) == SF_OK);
    CHECK(sf_i2c_cancel(bus) == SF_OK && !pending);
    CHECK(sf_i2c_cancel(bus) == SF_OK && completion.calls == 2);
    /* A blocking call aborts a stalled bus and keeps a result that beat it. */
    CHECK(sf_i2c_read(&device, rx, 3, 0) == SF_ERR_TIMEOUT && !pending);
    timing = BEFORE_CANCEL;
    CHECK(sf_i2c_read(&device, rx, 3, 0) == SF_ERR_IO && !pending);
    timing = IMMEDIATE;
    CHECK(sf_i2c_read(&device, rx, 3, 0) == SF_OK && completion.calls == 2);
    return 0;
}

static void *hold_bus(void *device)
{
    const uint8_t command = 0xff;
    return sf_i2c_write(device, &command, 1, 0) == SF_OK ? NULL : device;
}

static int check_contention(sf_i2c_bus_handle_t first, sf_i2c_bus_handle_t second)
{
    sf_i2c_device_t owner = {.bus = first, .address = 0x20};
    const sf_i2c_device_t other = {.bus = first, .address = 0x21, .clock_hz = 400000};
    const sf_i2c_device_t independent = {.bus = second, .address = 0x20};
    uint8_t rx[3];
    pthread_t thread;
    CHECK(pthread_create(&thread, NULL, hold_bus, &owner) == 0);
    pthread_mutex_lock(&gate);
    while (!entered) {
        pthread_cond_wait(&changed, &gate);
    }
    pthread_mutex_unlock(&gate);
    CHECK(sf_i2c_read(&other, rx, 3, 0) == SF_ERR_BUSY);
    CHECK(sf_i2c_read(&other, rx, 3, 5) == SF_ERR_TIMEOUT);
    completion_t completion = {0};
    CHECK(sf_i2c_read_async(&other, rx, 3, completed, &completion) == SF_ERR_BUSY);
    CHECK(sf_i2c_cancel(first) == SF_ERR_BUSY && !completion.calls);
    CHECK(sf_i2c_close(first) == SF_ERR_BUSY && rate[0] == 100000);
    CHECK(sf_i2c_read(&independent, rx, 3, 0) == SF_OK);
    CHECK(rx[0] == 2 && rx[1] == 0x20 && rx[2] == 0);
    pthread_mutex_lock(&gate);
    resume = true;
    pthread_cond_signal(&changed);
    pthread_mutex_unlock(&gate);
    void *result;
    CHECK(pthread_join(thread, &result) == 0 && !result);
    CHECK(sf_i2c_read(&other, rx, 3, 0) == SF_OK && rx[1] == 0x21 && rate[0] == 400000);
    return 0;
}

static int check_devices(sf_i2c_bus_handle_t bus)
{
    const uint8_t tx[] = {0, 0x10, 0x80};
    uint8_t rx[3];
    sf_i2c_device_t device = {.address = 0x20};
    CHECK(sf_i2c_read(NULL, rx, 3, 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_i2c_read(&device, rx, 3, 0) == SF_ERR_INVALID_ARG);
    device.bus = bus;
    CHECK(sf_i2c_write(&device, tx, 0, 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_i2c_write(&device, NULL, 3, 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_i2c_read(&device, rx, 0, 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_i2c_read(&device, NULL, 3, 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_i2c_read(&device, rx, 3, SF_DRIVER_MAX_WAIT_MS + 1) == SF_ERR_INVALID_ARG);
    CHECK(sf_i2c_write_read(&device, tx, 0, rx, 3, 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_i2c_write_read(&device, tx, 3, NULL, 3, 0) == SF_ERR_INVALID_ARG);
    for (unsigned address = 0; address <= 0x80; ++address) {
        device.address = address;
        if (address < 8 || address > 0x77) {
            CHECK(sf_i2c_read(&device, rx, 3, 0) == SF_ERR_INVALID_ARG);
        } else {
            CHECK(sf_i2c_read(&device, rx, 3, 0) == SF_OK && rx[1] == address);
        }
    }
    device.address = 0x144;
    CHECK(sf_i2c_read(&device, rx, 3, 0) == SF_ERR_INVALID_ARG);
    device.address = 0x44;
    const sf_i2c_device_t copy = device;
    device.clock_hz = 12345;
    CHECK(sf_i2c_write(&device, tx, 3, 0) == SF_ERR_NOT_SUPPORTED);
    device.clock_hz = 400000;
    CHECK(sf_i2c_write(&device, tx, 3, 0) == SF_OK && rate[0] == 400000);
    injected = SF_ERR_NACK;
    CHECK(sf_i2c_read(&copy, rx, 3, 0) == SF_ERR_NACK && rate[0] == 100000);
    injected = SF_OK;
    CHECK(sf_i2c_write_read(&device, tx, 3, rx, 3, 0) == SF_OK && rate[0] == 400000);
    CHECK(rx[0] == 1 && rx[1] == 0x44 && rx[2] == 3);
    CHECK(sf_i2c_write_reg8(&copy, 0x10, 0x55, 0) == SF_OK && rate[0] == 100000);
    CHECK(sf_i2c_read_reg8(&copy, 0x10, rx, 0) == SF_OK && rx[0] == 0x55);
    return 0;
}

int main(void)
{
    const sf_i2c_controller_t *controllers[] = {&sf_i2c1, &sf_i2c2, &sf_i2c3, &sf_i2c4};
    sf_i2c_bus_handle_t buses[4], extra = NULL;
    sf_i2c_bus_config_t config = {0};
    CHECK(sf_i2c_open(&sf_i2c1, &config, &extra) == SF_ERR_INVALID_ARG);
    config.clock_hz = 12345;
    CHECK(sf_i2c_open(&sf_i2c1, &config, &extra) == SF_ERR_NOT_SUPPORTED && !extra);
    config.clock_hz = 100000;
    CHECK(sf_i2c_open(NULL, &config, &extra) == SF_ERR_INVALID_ARG);
    CHECK(sf_i2c_open(&sf_i2c1, NULL, &extra) == SF_ERR_INVALID_ARG);
    CHECK(sf_i2c_open(&sf_i2c1, &config, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_i2c_close(NULL) == SF_ERR_INVALID_ARG);
    for (unsigned i = 0; i < 4; ++i) {
        config.clock_hz = i % 2 ? 400000 : 100000;
        CHECK(sf_i2c_open(controllers[i], &config, &buses[i]) == SF_OK);
        CHECK(sf_i2c_open(controllers[i], &config, &extra) == SF_ERR_BUSY && !extra);
        const sf_i2c_device_t sensor = {.bus = buses[i], .address = 0x44};
        uint8_t rx[3];
        CHECK(sf_i2c_read(&sensor, rx, 3, 0) == SF_OK && rx[0] == i + 1);
        CHECK(rate[i] == config.clock_hz);
    }
    CHECK(check_devices(buses[0]) == 0);
    CHECK(check_contention(buses[0], buses[1]) == 0);
    CHECK(check_async(buses[0]) == 0);
    for (unsigned i = 0; i < 4; ++i) {
        CHECK(sf_i2c_close(buses[i]) == SF_OK && !rate[i]);
        CHECK(sf_i2c_close(buses[i]) == SF_ERR_INVALID_STATE);
        const sf_i2c_device_t closed = {.bus = buses[i], .address = 0x44};
        uint8_t rx[3];
        CHECK(sf_i2c_read(&closed, rx, 3, 0) == SF_ERR_INVALID_STATE);
    }
    CHECK(sf_i2c_open(&sf_i2c1, &config, &extra) == SF_OK);
    CHECK(sf_i2c_close(extra) == SF_OK && opens == 5 && closes == 5);
    return 0;
}
