#ifndef SF_TSEN_H
#define SF_TSEN_H

#include "components/driver/error.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t raw;
    int32_t millicelsius;
} sf_tsen_sample_t;

/* One on-chip die temperature measurement on SF32LB52 in task context. The nominal
 * transfer function returns millidegrees Celsius without per-chip trim.
 * Returns SF_ERR_BUSY during another analog measurement. Only success
 * updates the sample. */
sf_err_t sf_tsen_read(sf_tsen_sample_t *sample);

#ifdef __cplusplus
}
#endif
#endif
