#include "components/flash_stub/lzma.h"

/* The format is defined by lzma-specification.txt in the LZMA SDK. */

enum {
    STATES = 12,
    POS_STATES = 16,
    LEN_STATES = 4,
    ALIGN_BITS = 4,
    MATCH_MIN = 2,

    /* Offsets into probs. */
    LEN_CHOICE = 0,
    LEN_CHOICE2 = 1,
    LEN_LOW = 2,
    LEN_MID = LEN_LOW + POS_STATES * 8,
    LEN_HIGH = LEN_MID + POS_STATES * 8,
    LEN_SIZE = LEN_HIGH + 256,

    IS_MATCH = 0,
    IS_REP = IS_MATCH + STATES * POS_STATES,
    IS_REP_G0 = IS_REP + STATES,
    IS_REP_G1 = IS_REP_G0 + STATES,
    IS_REP_G2 = IS_REP_G1 + STATES,
    IS_REP0_LONG = IS_REP_G2 + STATES,
    POS_SLOT = IS_REP0_LONG + STATES * POS_STATES,
    SPEC_POS = POS_SLOT + LEN_STATES * 64,
    ALIGN = SPEC_POS + 128 - 14,
    LEN_MATCH = ALIGN + (1 << ALIGN_BITS),
    LEN_REP = LEN_MATCH + LEN_SIZE,
    LITERAL = LEN_REP + LEN_SIZE,
};
_Static_assert(LITERAL == LZMA_PROBS - (0x300 << LZMA_LCLP_MAX), "probability layout");

typedef struct {
    uint32_t range, code, pos, mask;
    const uint8_t *in;
} coder_t;

#define INLINE __attribute__((always_inline)) static inline

INLINE void normalize(coder_t *rc)
{
    if (rc->range < 1u << 24) {
        rc->range <<= 8;
        rc->code = rc->code << 8 | rc->in[rc->pos++ & rc->mask];
    }
}

INLINE unsigned bit(coder_t *rc, uint16_t *prob)
{
    normalize(rc);
    const uint32_t p = *prob;
    const uint32_t bound = (rc->range >> 11) * p;
    if (rc->code < bound) {
        rc->range = bound;
        *prob = (uint16_t)(p + ((2048 - p) >> 5));
        return 0;
    }
    rc->range -= bound;
    rc->code -= bound;
    *prob = (uint16_t)(p - (p >> 5));
    return 1;
}

static unsigned tree(coder_t *rc, uint16_t *probs, unsigned bits)
{
    unsigned symbol = 1;
    for (unsigned i = 0; i < bits; ++i) {
        symbol = symbol << 1 | bit(rc, &probs[symbol]);
    }
    return symbol - (1u << bits);
}

static unsigned reverse_tree(coder_t *rc, uint16_t *probs, unsigned bits)
{
    unsigned symbol = 1, value = 0;
    for (unsigned i = 0; i < bits; ++i) {
        const unsigned b = bit(rc, &probs[symbol]);
        symbol = symbol << 1 | b;
        value |= b << i;
    }
    return value;
}

static unsigned length(coder_t *rc, uint16_t *probs, unsigned pos_state)
{
    if (!bit(rc, &probs[LEN_CHOICE])) {
        return tree(rc, &probs[LEN_LOW + pos_state * 8], 3);
    }
    if (!bit(rc, &probs[LEN_CHOICE2])) {
        return 8 + tree(rc, &probs[LEN_MID + pos_state * 8], 3);
    }
    return 16 + tree(rc, &probs[LEN_HIGH], 8);
}

static uint32_t distance(coder_t *rc, uint16_t *probs, unsigned len)
{
    const unsigned len_state = len < LEN_STATES ? len : LEN_STATES - 1;
    const unsigned slot = tree(rc, &probs[POS_SLOT + len_state * 64], 6);
    if (slot < 4) {
        return slot;
    }
    const unsigned bits = (slot >> 1) - 1;
    uint32_t dist = (2 | (slot & 1)) << bits;
    if (slot < 14) {
        /* Tree index 0 is unused, so the trees overlap by one. */
        return dist + reverse_tree(rc, &probs[SPEC_POS + dist - slot], bits);
    }
    uint32_t direct = 0;
    for (unsigned i = bits - ALIGN_BITS; i; --i) {
        normalize(rc);
        rc->range >>= 1;
        const uint32_t one = rc->code >= rc->range;
        rc->code -= rc->range & (0u - one);
        direct = direct << 1 | one;
    }
    return dist + (direct << ALIGN_BITS) + reverse_tree(rc, &probs[ALIGN], ALIGN_BITS);
}

bool lzma_init(lzma_t *z, uint8_t props)
{
    if (props >= 9 * 5 * 5) {
        return false;
    }
    z->lc = props % 9;
    z->lp = props / 9 % 5;
    z->pb = props / 45;
    if (z->lc + z->lp > LZMA_LCLP_MAX) {
        return false;
    }
    z->out_pos = 0;
    z->state = 0;
    z->started = false;
    for (unsigned i = 0; i < 4; ++i) {
        z->rep[i] = 0;
    }
    for (unsigned i = 0; i < LZMA_PROBS; ++i) {
        z->probs[i] = 1024;
    }
    return true;
}

lzma_result_t lzma_decode(lzma_t *z, uint32_t in_end, bool last, uint32_t stop)
{
    if (!z->started) {
        if (in_end - z->in_pos < 5) {
            return last ? LZMA_CORRUPT : LZMA_STARVED;
        }
        if (z->in[z->in_pos++ & z->in_mask]) {
            return LZMA_CORRUPT;
        }
        z->code = 0;
        for (unsigned i = 0; i < 4; ++i) {
            z->code = z->code << 8 | z->in[z->in_pos++ & z->in_mask];
        }
        z->range = UINT32_MAX;
        z->started = true;
    }

    coder_t rc = {z->range, z->code, z->in_pos, z->in_mask, z->in};
    uint8_t *const out = z->out;
    const uint32_t mask = z->out_mask, size = z->size;
    uint16_t *const probs = z->probs;
    uint32_t pos = z->out_pos;
    uint32_t rep0 = z->rep[0];
    unsigned state = z->state;
    lzma_result_t result = LZMA_OK;
    if (stop > size) {
        stop = size;
    }

    while (pos < stop) {
        if (in_end - rc.pos < LZMA_SYMBOL_IN && !last) {
            result = LZMA_STARVED;
            break;
        }
        const unsigned pos_state = pos & ((1u << z->pb) - 1);
        if (!bit(&rc, &probs[IS_MATCH + state * POS_STATES + pos_state])) {
            const uint32_t previous = pos ? out[(pos - 1) & mask] : 0;
            const uint32_t context =
                ((pos & ((1u << z->lp) - 1)) << z->lc) + (previous >> (8 - z->lc));
            uint16_t *literal = &probs[LITERAL + 0x300 * context];
            unsigned symbol = 1;
            if (state >= 7) {
                unsigned match = out[(pos - rep0 - 1) & mask];
                do {
                    const unsigned expected = match >> 7 & 1;
                    match <<= 1;
                    const unsigned b = bit(&rc, &literal[((1 + expected) << 8) + symbol]);
                    symbol = symbol << 1 | b;
                    if (b != expected) {
                        break;
                    }
                } while (symbol < 0x100);
            }
            while (symbol < 0x100) {
                symbol = symbol << 1 | bit(&rc, &literal[symbol]);
            }
            out[pos++ & mask] = (uint8_t)symbol;
            state = state < 4 ? 0 : state < 10 ? state - 3 : state - 6;
        } else {
            unsigned len;
            if (!bit(&rc, &probs[IS_REP + state])) {
                z->rep[3] = z->rep[2];
                z->rep[2] = z->rep[1];
                z->rep[1] = rep0;
                len = length(&rc, &probs[LEN_MATCH], pos_state);
                state = state < 7 ? 7 : 10;
                rep0 = distance(&rc, probs, len);
            } else {
                if (!bit(&rc, &probs[IS_REP_G0 + state])) {
                    if (!bit(&rc, &probs[IS_REP0_LONG + state * POS_STATES + pos_state])) {
                        if (rep0 >= pos) {
                            result = LZMA_CORRUPT;
                            break;
                        }
                        state = state < 7 ? 9 : 11;
                        out[pos & mask] = out[(pos - rep0 - 1) & mask];
                        ++pos;
                        continue;
                    }
                } else {
                    uint32_t next;
                    if (!bit(&rc, &probs[IS_REP_G1 + state])) {
                        next = z->rep[1];
                    } else {
                        if (!bit(&rc, &probs[IS_REP_G2 + state])) {
                            next = z->rep[2];
                        } else {
                            next = z->rep[3];
                            z->rep[3] = z->rep[2];
                        }
                        z->rep[2] = z->rep[1];
                    }
                    z->rep[1] = rep0;
                    rep0 = next;
                }
                len = length(&rc, &probs[LEN_REP], pos_state);
                state = state < 7 ? 8 : 11;
            }
            len += MATCH_MIN;
            if (rep0 >= pos || rep0 >= z->dict || len > size - pos) {
                result = LZMA_CORRUPT;
                break;
            }
            for (uint32_t from = pos - rep0 - 1; len; --len) {
                out[pos++ & mask] = out[from++ & mask];
            }
        }
        /* Only possible with last set. The bytes past the end were stale. */
        if ((int32_t)(in_end - rc.pos) < 0) {
            result = LZMA_CORRUPT;
            break;
        }
    }

    z->range = rc.range;
    z->code = rc.code;
    z->in_pos = rc.pos;
    z->out_pos = pos;
    z->rep[0] = rep0;
    z->state = (uint8_t)state;
    return result;
}
