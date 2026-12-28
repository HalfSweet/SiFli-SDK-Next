#ifndef SF_EFUSE_H
#define SF_EFUSE_H

#include "components/driver/error.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t bytes[16];
} sf_chip_uid_t;

/* Read the factory device ID in ascending byte order. The caller owns the
 * output and must serialize with power changes. HCLK cannot change meanwhile. Task context only.
 * Errors leave the output untouched. No programming operations are exposed. */
sf_err_t sf_efuse_read_uid(sf_chip_uid_t *out);

#ifdef __cplusplus
}
#endif
#endif
