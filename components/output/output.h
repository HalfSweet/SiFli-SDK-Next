#ifndef SF_OUTPUT_H
#define SF_OUTPUT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One owner per pin, synchronous and bounded, application context. Open sets
 * logical low. Write and latch require a successfully opened pin.
 * Each operation reports success. Latch requires a non-null destination
 * and returns the commanded logical level there only on success. */
bool sf_output_open(uint32_t pin);
bool sf_output_write(uint32_t pin, bool high);
bool sf_output_latch(uint32_t pin, bool *high);

#ifdef __cplusplus
}
#endif

#endif
