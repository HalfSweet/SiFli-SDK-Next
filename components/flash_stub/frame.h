#ifndef SF_FLASH_STUB_FRAME_H
#define SF_FLASH_STUB_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "components/flash_stub/protocol.h"

/* COBS frames whose delimiter is 0x05 and which start and end with it. The eight-byte
 * sequence that wakes the UART debugger contains 0x05 between two other bytes, so no
 * frame content can produce it. */
enum {
    FRAME_DELIMITER = 0x05,
    FRAME_BODY = 2 + 16 + STUB_DATA_MAX, /* Type, tag and payload. */
    FRAME_WIRE = FRAME_BODY + 4 + (FRAME_BODY + 4) / 254 + 3,
};

typedef struct {
    uint8_t body[FRAME_BODY + 4];
    uint32_t length; /* Of the frame that frame_receive() has just completed. */
    uint32_t size;
    uint8_t code, run;
    bool started, bad;
} frame_rx_t;

/* Consume bytes up to the end of the next valid frame. Returns true if there is one in
 * body until the next call. Anything else on the line is skipped. */
bool frame_receive(frame_rx_t *rx, const uint8_t *in, size_t size, size_t *used);

typedef struct {
    uint8_t *out;
    uint32_t size, mark, crc;
} frame_tx_t;

/* Encode one frame of up to FRAME_BODY bytes into out, which holds FRAME_WIRE. */
void frame_begin(frame_tx_t *tx, uint8_t *out, uint8_t type, uint8_t tag);
void frame_put(frame_tx_t *tx, const void *data, size_t size);
void frame_put_u32(frame_tx_t *tx, uint32_t value);
uint32_t frame_end(frame_tx_t *tx);

static inline uint32_t load_u32(const uint8_t *in)
{
    return in[0] | (uint32_t)in[1] << 8 | (uint32_t)in[2] << 16 | (uint32_t)in[3] << 24;
}

#endif
