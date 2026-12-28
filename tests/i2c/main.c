/* Unicorn supplies idle lines, two failing addresses and a byte stream. */
#include "components/i2c_master/i2c_master.h"
#include "components/runtime/api.h"

static int exercise(sf_i2c_bus_handle_t bus, uint16_t address)
{
    const uint8_t tx[] = {0, 0x55, 0x80};
    uint8_t rx[3] = {0};
    const sf_i2c_device_t device = {.bus = bus, .address = address};
    sf_i2c_device_t fast = device;
    fast.clock_hz = 125000;
    if (sf_i2c_write(&fast, tx, sizeof(tx), 0) != SF_ERR_NOT_SUPPORTED) {
        return __LINE__;
    }
    fast.clock_hz = 400000;

    sf_i2c_device_t fault = {.bus = bus, .address = 0x68};
    if (sf_i2c_write_read(&fault, tx, sizeof(tx), rx, sizeof(rx), 0) != SF_ERR_NACK) {
        return __LINE__;
    }
    fault.address = 0x69;
    if (sf_i2c_write(&fault, tx, sizeof(tx), 0) != SF_ERR_TIMEOUT) {
        return __LINE__;
    }
    if (sf_i2c_write(&device, tx, sizeof(tx), 0) != SF_OK) {
        return __LINE__;
    }
    if (sf_i2c_write_read(&fast, tx, 2, rx, sizeof(rx), 0) != SF_OK || rx[0] != 10 || rx[1] != 11 ||
        rx[2] != 12) {
        return __LINE__;
    }
    /* The original device inherits the bus default again. */
    if (sf_i2c_read(&device, rx, sizeof(rx), 0) != SF_OK || rx[0] != 20 || rx[1] != 21 ||
        rx[2] != 22) {
        return __LINE__;
    }
    return 0;
}

int sf_app_main(void)
{
    const sf_i2c_controller_t *const controllers[] = {&sf_i2c1, &sf_i2c2, &sf_i2c3, &sf_i2c4};
    const sf_i2c_bus_config_t config = {.clock_hz = 100000};
    sf_i2c_bus_handle_t buses[4];
    for (unsigned i = 0; i < 4; ++i) {
        if (sf_i2c_open(controllers[i], &config, &buses[i]) != SF_OK) {
            return __LINE__;
        }
    }
    for (unsigned i = 0; i < 4; ++i) {
        int status = exercise(buses[i], 0x59 + i);
        if (status) {
            return status;
        }
    }
    for (unsigned i = 0; i < 4; ++i) {
        if (sf_i2c_close(buses[i]) != SF_OK) {
            return __LINE__;
        }
    }
    return 0;
}
