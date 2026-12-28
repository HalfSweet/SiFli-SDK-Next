#ifndef SF_COREMARK_BENCHMARK_H
#define SF_COREMARK_BENCHMARK_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Run the 2 KiB performance and validation workloads once each.
 * The caller provides a quiet core and a run shorter than 2^32 cycles per seed. */
bool sf_coremark_run(uint32_t iterations);

#ifdef __cplusplus
}
#endif

#endif
