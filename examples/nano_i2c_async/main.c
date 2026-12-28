#include "components/boards/nano/i2c.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include "components/sht30/sht30.h"
#include <stdatomic.h>

/* This application is the only client of I2C1. Inspect sample after success. */
volatile sht30_sample_t sample;
static uint8_t frame[6];
static atomic_int completion;
enum { PENDING = -1 };

static void on_complete(void *context, sf_err_t status)
{
    atomic_int *result = context;
    atomic_store_explicit(result, status, memory_order_release);
}

static sf_err_t wait_for_transfer(sf_i2c_bus_handle_t bus)
{
    for (unsigned i = 0; i < 50; ++i) {
        int result = atomic_load_explicit(&completion, memory_order_acquire);
        if (result != PENDING) {
            return (sf_err_t)result;
        }
        /* The task can do other work here while the IRQ moves bytes. */
        sf_sleep_ms(1);
    }
    sf_err_t err = sf_i2c_cancel(bus);
    if (err != SF_OK) {
        return err;
    }
    /* Completion may have won the race with cancellation. */
    int result = atomic_load_explicit(&completion, memory_order_acquire);
    return result == PENDING ? SF_ERR_TIMEOUT : (sf_err_t)result;
}

int sf_app_main(void)
{
    sf_i2c_bus_handle_t bus;
    sf_err_t err = sf_nano_i2c_open(&bus);
    if (err != SF_OK) {
        return err;
    }
    const sf_i2c_device_t sensor = {.bus = bus, .address = 0x44};
    static const uint8_t command[] = {0x24, 0x00};
    /* Arm the completion flag before submit. An IRQ can arrive immediately. */
    atomic_store(&completion, PENDING);
    err = sf_i2c_write_async(&sensor, command, sizeof(command), on_complete, &completion);
    if (err == SF_OK) {
        err = wait_for_transfer(bus);
    }
    if (err == SF_OK) {
        sf_sleep_ms(20); /* The bus is idle during the sensor conversion. */
        atomic_store(&completion, PENDING);
        err = sf_i2c_read_async(&sensor, frame, sizeof(frame), on_complete, &completion);
        if (err == SF_OK) {
            err = wait_for_transfer(bus);
        }
    }
    sf_err_t closed = sf_i2c_close(bus);
    if (err != SF_OK || closed != SF_OK) {
        return err == SF_OK ? closed : err;
    }
    sht30_sample_t value;
    err = sht30_decode(frame, &value);
    if (err == SF_OK) {
        sample = value;
    }
    return err;
}
