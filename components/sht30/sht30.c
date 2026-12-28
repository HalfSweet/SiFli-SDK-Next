#include "components/sht30/sht30.h"
#include "components/runtime/time.h"

/* Sensirion SHT3x-DIS datasheet, sections 4.3, 4.12 and 4.13. */
static uint8_t word_crc(const uint8_t *word)
{
    uint8_t crc = 0xff;
    for (unsigned i = 0; i < 2; ++i) {
        crc ^= word[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (uint8_t)((crc << 1) ^ ((crc & 0x80) ? 0x31 : 0));
        }
    }
    return crc;
}

static uint32_t scale(const uint8_t *word, uint32_t span)
{
    uint32_t raw = ((uint32_t)word[0] << 8) | word[1];
    return (uint32_t)(((uint64_t)raw * span + 32767u) / 65535u);
}

sf_err_t sht30_measure(const sf_i2c_device_t *device, sht30_sample_t *out)
{
    if (!device || !out) {
        return SF_ERR_INVALID_ARG;
    }
    const uint8_t command[] = {0x24, 0x00}; /* High repeatability, no clock stretching. */
    sf_err_t err = sf_i2c_write(device, command, sizeof(command), 50);
    if (err != SF_OK) {
        return err;
    }

    /* Leave the bus free during the conversion (up to 15.5 ms). */
    sf_sleep_ms(20);
    uint8_t data[6];
    err = sf_i2c_read(device, data, sizeof(data), 50);
    return err == SF_OK ? sht30_decode(data, out) : err;
}

sf_err_t sht30_decode(const uint8_t data[6], sht30_sample_t *out)
{
    if (!data || !out) {
        return SF_ERR_INVALID_ARG;
    }
    if (word_crc(data) != data[2] || word_crc(data + 3) != data[5]) {
        return SF_ERR_IO;
    }
    out->temperature_mc = (int32_t)scale(data, 175000) - 45000;
    out->humidity_milli_pct = scale(data + 3, 100000);
    return SF_OK;
}
