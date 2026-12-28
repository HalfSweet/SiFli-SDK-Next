#ifndef SF57_PSRAM_H
#define SF57_PSRAM_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Cold start on HXT48. Read the PSRAM type from the package ID, prepare MPI1 with
 * its output disabled, wait for the 1.8 V supply and route the pads of the memory.
 * Call it before sf_psram_init(). */
bool sf57_psram_prepare(void);

#ifdef __cplusplus
}
#endif
#endif
