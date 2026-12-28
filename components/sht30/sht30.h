#ifndef SF_SHT30_H
#define SF_SHT30_H

#include "components/i2c_master/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int32_t temperature_mc;      /* Thousandths of a degree Celsius. */
    uint32_t humidity_milli_pct; /* 0 to 100000 for 0 to 100 percent RH. */
} sht30_sample_t;

/* Decode a six-byte measurement in wire order. Both CRCs must pass before
 * the output changes. This function does not access the bus. */
sf_err_t sht30_decode(const uint8_t data[6], sht30_sample_t *out);

/* Borrow an idle SHT30-DIS at 0x44 or 0x45 for one measurement. Serialize calls on
 * this sensor from task context. Only a successful read changes *out. */
sf_err_t sht30_measure(const sf_i2c_device_t *device, sht30_sample_t *out);

#ifdef __cplusplus
}
#endif

#endif
