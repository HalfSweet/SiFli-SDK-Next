#ifndef SF_PSRAM_SF58_H
#define SF_PSRAM_SF58_H

#include <stdbool.h>
#include <stdint.h>

typedef struct sf_psram_config sf_psram_config_t;

/* Raise HCLK to 240 MHz and lock the 240 MHz floor before starting MPI1/MPI2.
 * Board BSPs enable any external PSRAM power rail before calling this helper. */
bool sf58_psram_prepare(void);

/* Referenced by generated sf_psram_configs[] for each enabled x16 HPI PSRAM bank. */
bool sf58_psram_start(const sf_psram_config_t *cfg, uint16_t *id);

#endif
