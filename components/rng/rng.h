#ifndef SF_RNG_H
#define SF_RNG_H

#include "components/driver/error.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Fill an arbitrary byte range from the HCPU random number peripheral.
 * Task context only. A zero-length request is a no-op. A failed operation
 * clears any prefix produced by this call. Discard the buffer on error. */
sf_err_t sf_rng_fill(void *buffer, size_t size);

#ifdef __cplusplus
}
#endif
#endif
