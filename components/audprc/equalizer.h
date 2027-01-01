#ifndef SF_AUDPRC_EQUALIZER_H
#define SF_AUDPRC_EQUALIZER_H

#include <stdint.h>

/* The equalizer of the playback path is a chain of second-order sections: up to
 * 10 on SF32LB52 and 16 on SF32LB57. Each section computes
 *
 *     y[n] = b0 x[n] + b1 x[n-1] + b2 x[n-2] - a1 y[n-1] - a2 y[n-2]
 *
 * from five register words in the order b0, b1, -a1, b2, -a2. A word holds 24
 * bits: signed with 21 fractional bits, from -4 up to 4. The vendor tool
 * SiFli_EQ exports tables of these words. */
#define SF_AUDPRC_EQ_WORDS 5u

/* One value as its word, as SiFli_EQ makes it: half a step rounds up, and a
 * value beyond the range takes the nearest word. Constant for a constant. */
#define SF_AUDPRC_EQ_WORD(value)                                                                   \
    ((value) * 4194304 >= 16777215 ? 0x7FFFFFu                                                     \
     : (value) < -4                                                                                \
         ? 0x800000u                                                                               \
         : (uint32_t)((int32_t)(((value) * 4194304 + 16777217) / 2) - 8388608) & 0xFFFFFFu)

/* The words of one section from the coefficients of the transfer function
 * (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2) that filter design gives. */
#define SF_AUDPRC_EQ_STAGE(b0, b1, b2, a1, a2)                                                     \
    SF_AUDPRC_EQ_WORD(b0), SF_AUDPRC_EQ_WORD(b1), SF_AUDPRC_EQ_WORD(-(a1)), SF_AUDPRC_EQ_WORD(b2), \
        SF_AUDPRC_EQ_WORD(-(a2))

#endif
