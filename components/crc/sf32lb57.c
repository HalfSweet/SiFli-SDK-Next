/* SF32LB57 HCPU CRC1 */
#include "components/crc/crc.h"
#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "components/power/lock.h"
#include "ll_crc.h"
#include <stdatomic.h>

typedef struct {
    uint32_t polynomial, initial, control, xor_out;
} profile_t;

static const profile_t profiles[] = {
    [SF_CRC_32_ISO_HDLC] = {0x04c11db7, UINT32_MAX,
                            LL_CRC_POLYSIZE_32B | LL_CRC_REV_IN_BY_BYTE | LL_CRC_REV_OUT_ENABLE,
                            UINT32_MAX},
    [SF_CRC_16_CCITT_FALSE] = {0x1021, 0xffff, LL_CRC_POLYSIZE_16B, 0},
    [SF_CRC_8_SMBUS] = {0x07, 0, LL_CRC_POLYSIZE_8B, 0},
};
static atomic_flag busy = ATOMIC_FLAG_INIT;

static sf_err_t push(const uint8_t *bytes, size_t size, uint32_t control)
{
    while (size) {
        /* SiFli feeds the low byte first. Pack tails without touching adjacent bytes. */
        unsigned count = size < 4 ? (unsigned)size : 4;
        uint32_t value = 0;
        for (unsigned i = 0; i < count; ++i) {
            value |= (uint32_t)*bytes++ << (8 * i);
        }
        WRITE_REG(hwp_crc1->CR, control | ((count - 1u) << CRC_CR_DATASIZE_Pos));
        WRITE_REG(hwp_crc1->DR, value);
        unsigned left = 10000;
        for (;;) {
            uint32_t status = READ_REG(hwp_crc1->SR);
            if (status & CRC_SR_OVERFLOW) {
                return SF_ERR_IO;
            }
            if (status & CRC_SR_DONE) {
                break;
            }
            if (!--left) {
                return SF_ERR_TIMEOUT;
            }
        }
        size -= count;
    }
    return SF_OK;
}

sf_err_t sf_crc_compute(sf_crc_algorithm_t algorithm, const void *data, size_t size, uint32_t *out)
{
    if ((unsigned)algorithm >= sizeof(profiles) / sizeof(profiles[0]) || !out || (size && !data)) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    const profile_t *profile = &profiles[algorithm];
    if (!size) {
        *out = profile->initial ^ profile->xor_out;
        return SF_OK;
    }
    if (atomic_flag_test_and_set_explicit(&busy, memory_order_acquire)) {
        return SF_ERR_BUSY;
    }
    sf_power_acquire();
    sf_clock_enable(SF_GATE_CRC1);
    ll_crc_set_init(hwp_crc1, profile->initial);
    ll_crc_set_poly(hwp_crc1, profile->polynomial);
    WRITE_REG(hwp_crc1->CR, profile->control);
    ll_crc_reset(hwp_crc1);
    sf_err_t err = push(data, size, profile->control);
    if (err == SF_OK) {
        *out = ll_crc_read_result(hwp_crc1) ^ profile->xor_out;
    }
    sf_clock_disable(SF_GATE_CRC1);
    sf_power_release();
    atomic_flag_clear_explicit(&busy, memory_order_release);
    return err;
}
