/* Exercise actual firmware vectors with the MMIO model in i2c_async_test.py. */
#include "components/i2c_master/i2c_master.h"
#include "components/runtime/api.h"
#include "ll_i2c.h"

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr))                                                                               \
            return __LINE__;                                                                       \
    } while (0)

typedef struct {
    volatile unsigned calls;
    volatile unsigned vector;
    volatile sf_err_t result;
    uint8_t rx[2];
} request_t;

static void complete(void *context, sf_err_t result)
{
    request_t *request = context;
    request->result = result;
    request->vector = __get_IPSR();
    ++request->calls;
}

/* Unicorn intercepts this function at entry, updates SR and DBR, runs the
 * requested vector in exception context and resumes the calling thread. */
__attribute__((noinline)) void deliver(unsigned port, uint32_t status, unsigned data)
{
    __asm volatile("" : : "r"(port), "r"(status), "r"(data) : "memory");
}

static int exercise(unsigned i, sf_i2c_device_t *device, request_t *req)
{
    const uint8_t data = 0x34;
    static const IRQn_Type irqs[] = {I2C1_IRQn, I2C2_IRQn, I2C3_IRQn, I2C4_IRQn};
    CHECK(sf_i2c_read(device, req->rx, 1, 10) == SF_ERR_BUSY);
    CHECK(sf_i2c_write_async(device, &data, 1, complete, req) == SF_ERR_BUSY);
    CHECK(sf_i2c_close(device->bus) == SF_ERR_BUSY);
    deliver(i, 0, 0);         /* Spurious vector. */
    deliver(i, I2C_SR_TE, 0); /* Write address. */
    deliver(i, I2C_SR_TE, 0);
    deliver(i, I2C_SR_TE, 0);
    deliver(i, I2C_SR_TE, 0); /* Read address. */
    deliver(i, I2C_SR_RF, 11);
    deliver(i, I2C_SR_RF | I2C_SR_NACK, 22);
    CHECK(!req->calls && sf_i2c_close(device->bus) == SF_ERR_BUSY);
    deliver(i, I2C_SR_MSD, 0);
    deliver(i, 0, 0); /* Stale notification. */
    CHECK(req->calls == 1 && req->result == SF_OK && req->vector == 16u + irqs[i]);
    CHECK(req->rx[0] == 11 && req->rx[1] == 22);

    NVIC_EnableIRQ(irqs[i]);
    CHECK(sf_i2c_read_async(device, req->rx, 1, complete, req) == SF_ERR_BUSY);
    CHECK(NVIC_GetEnableIRQ(irqs[i]));
    NVIC_DisableIRQ(irqs[i]);

    CHECK(sf_i2c_read_async(device, req->rx, 1, complete, req) == SF_OK);
    deliver(i, I2C_SR_TE, 0);
    deliver(i, I2C_SR_RF | I2C_SR_NACK | I2C_SR_MSD, 33);
    CHECK(req->calls == 2 && req->result == SF_OK && req->rx[0] == 33);

    CHECK(sf_i2c_write_async(device, &data, 1, complete, req) == SF_OK);
    deliver(i, I2C_SR_TE, 0);
    deliver(i, I2C_SR_TE | I2C_SR_MSD, 0);
    CHECK(req->calls == 3 && req->result == SF_OK);

    CHECK(sf_i2c_read_async(device, req->rx, 1, complete, req) == SF_OK);
    deliver(i, I2C_SR_TE | I2C_SR_NACK, 0);
    deliver(i, 0, 0);
    CHECK(req->calls == 4 && req->result == SF_ERR_NACK);
    CHECK(sf_i2c_write_async(device, &data, 1, complete, req) == SF_OK);
    deliver(i, I2C_SR_TE, 0);
    deliver(i, I2C_SR_NACK | I2C_SR_BED, 0);
    CHECK(req->calls == 5 && req->result == SF_ERR_NACK);
    CHECK(sf_i2c_write_async(device, &data, 1, complete, req) == SF_OK);
    deliver(i, I2C_SR_ALD | I2C_SR_TE, 0);
    CHECK(req->calls == 6 && req->result == SF_ERR_IO);

    CHECK(sf_i2c_read_async(device, req->rx, 1, complete, req) == SF_OK);
    deliver(i, I2C_SR_TE, 0);
    deliver(i, I2C_SR_RF | I2C_SR_OF, 44);
    CHECK(req->calls == 7 && req->result == SF_ERR_IO && req->rx[0] == 33);

    CHECK(sf_i2c_read_async(device, req->rx, 1, complete, req) == SF_OK);
    deliver(i, I2C_SR_TE, 0);
    CHECK(sf_i2c_cancel(device->bus) == SF_OK && sf_i2c_cancel(device->bus) == SF_OK);
    deliver(i, 0, 0);
    CHECK(req->calls == 7 && req->rx[0] == 33);
    CHECK(sf_i2c_write(device, &data, 1, 0) == SF_ERR_BUSY); /* STOP still pending. */
    CHECK(sf_i2c_write(device, &data, 1, 0) == SF_OK);
    CHECK(sf_i2c_read_async(device, req->rx, 1, complete, req) == SF_OK);
    CHECK(sf_i2c_cancel(device->bus) == SF_OK);
    CHECK(sf_i2c_close(device->bus) == SF_OK);
    CHECK(sf_i2c_cancel(device->bus) == SF_ERR_INVALID_STATE);
    CHECK(sf_i2c_read_async(device, req->rx, 1, complete, req) == SF_ERR_INVALID_STATE);
    deliver(i, 0, 0); /* An inactive vector may not touch clock-gated hardware. */
    CHECK(req->calls == 7);
    return 0;
}

int sf_app_main(void)
{
    const sf_i2c_controller_t *controllers[] = {&sf_i2c1, &sf_i2c2, &sf_i2c3, &sf_i2c4};
    const sf_i2c_bus_config_t config = {.clock_hz = 100000};
    const uint8_t tx[] = {0x70, 0x80};
    sf_i2c_device_t devices[4];
    request_t requests[4] = {0};
    CHECK(sf_i2c_cancel(NULL) == SF_ERR_INVALID_ARG);
    for (unsigned i = 0; i < 4; ++i) {
        sf_i2c_device_t *d = &devices[i];
        request_t *r = &requests[i];
        CHECK(sf_i2c_open(controllers[i], &config, &d->bus) == SF_OK);
        d->address = 0x144;
        d->clock_hz = 400000;
        CHECK(sf_i2c_read_async(d, r->rx, 2, complete, r) == SF_ERR_INVALID_ARG);
        d->address = 0x44 + i;
        CHECK(sf_i2c_read_async(d, r->rx, 2, NULL, r) == SF_ERR_INVALID_ARG);
        CHECK(sf_i2c_write_async(d, tx, 0, complete, r) == SF_ERR_INVALID_ARG);
        CHECK(sf_i2c_write_read_async(d, tx, 2, NULL, 1, complete, r) == SF_ERR_INVALID_ARG);
        d->clock_hz = 123;
        CHECK(sf_i2c_read_async(d, r->rx, 1, complete, r) == SF_ERR_NOT_SUPPORTED);
        d->clock_hz = 400000;
        CHECK(sf_i2c_write_read_async(d, tx, 2, r->rx, 2, complete, r) == SF_OK);
        /* The submitted address and rate have value semantics. */
        d->address = 0x55;
        d->clock_hz = 0;
    }
    for (unsigned n = 4; n; --n) {
        unsigned i = n - 1;
        int status = exercise(i, &devices[i], &requests[i]);
        if (status) {
            return status;
        }
    }
    return 0;
}
