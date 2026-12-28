#ifndef SF_CRC_H
#define SF_CRC_H

#include "components/driver/error.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SF_CRC_32_ISO_HDLC,
    SF_CRC_16_CCITT_FALSE,
    SF_CRC_8_SMBUS,
} sf_crc_algorithm_t;

/* One HCPU CRC1 transaction. Accepts arbitrary alignment and a null pointer
 * for empty input. A concurrent caller gets SF_ERR_BUSY. Only success sets out. */
sf_err_t sf_crc_compute(sf_crc_algorithm_t algorithm, const void *data, size_t size, uint32_t *out);

#ifdef __cplusplus
}
#endif
#endif
