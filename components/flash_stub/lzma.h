#ifndef SF_FLASH_STUB_LZMA_H
#define SF_FLASH_STUB_LZMA_H

#include <stdbool.h>
#include <stdint.h>

/* An LZMA1 decoder between two power-of-two rings. The output ring is the dictionary at
 * the same time. Positions count bytes since the start of the stream. */

enum {
    LZMA_SYMBOL_IN = 20,   /* Most input that one symbol consumes. */
    LZMA_SYMBOL_OUT = 273, /* Most output that one symbol produces. */
    LZMA_LCLP_MAX = 3,
    LZMA_PROBS = 1846 + (0x300 << LZMA_LCLP_MAX),
};

typedef struct {
    const uint8_t *in;
    uint8_t *out;
    uint32_t in_mask, out_mask;
    uint32_t in_pos, out_pos;
    uint32_t size; /* Of the whole output. */
    uint32_t dict; /* Longest distance. */

    uint32_t range, code;
    uint32_t rep[4];
    uint8_t state, lc, lp, pb;
    bool started;
    uint16_t probs[LZMA_PROBS];
} lzma_t;

typedef enum { LZMA_OK, LZMA_STARVED, LZMA_CORRUPT } lzma_result_t;

/* The caller fills in the rings, their masks, in_pos, size and dict. */
bool lzma_init(lzma_t *z, uint8_t props);

/* Decode whole symbols until out_pos reaches stop, so up to LZMA_SYMBOL_OUT - 1 bytes
 * past it but never past size. in_end is the end of the available input. LZMA_STARVED
 * asks for more of it. With last set there is no more. */
lzma_result_t lzma_decode(lzma_t *z, uint32_t in_end, bool last, uint32_t stop);

#endif
