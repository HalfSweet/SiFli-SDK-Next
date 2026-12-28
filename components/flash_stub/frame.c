#include "components/flash_stub/frame.h"

#include "components/crc/crc32.h"

static void store(frame_rx_t *rx, uint8_t value)
{
    if (rx->size < sizeof(rx->body)) {
        rx->body[rx->size++] = value;
    } else {
        rx->bad = true;
    }
}

bool frame_receive(frame_rx_t *rx, const uint8_t *in, size_t size, size_t *used)
{
    for (size_t i = 0; i < size; ++i) {
        const uint8_t value = in[i] ^ FRAME_DELIMITER;
        if (!value) {
            const uint32_t n = rx->size;
            const bool whole = !rx->bad && !rx->run && n >= 6 &&
                               sf_crc32(0, rx->body, n - 4) == load_u32(rx->body + n - 4);
            rx->size = 0;
            rx->run = 0;
            rx->started = rx->bad = false;
            if (whole) {
                rx->length = n - 4;
                *used = i + 1;
                return true;
            }
        } else if (rx->run) {
            store(rx, value);
            --rx->run;
        } else {
            if (rx->started && rx->code != 0xff) {
                store(rx, 0);
            }
            rx->started = true;
            rx->code = value;
            rx->run = value - 1;
        }
    }
    *used = size;
    return false;
}

static void emit(frame_tx_t *tx, uint8_t value)
{
    if (value) {
        tx->out[tx->size++] = value ^ FRAME_DELIMITER;
    }
    const uint32_t code = tx->size - tx->mark;
    if (!value || code == 0xff) {
        tx->out[tx->mark] = (uint8_t)code ^ FRAME_DELIMITER;
        tx->mark = tx->size++;
    }
}

void frame_put(frame_tx_t *tx, const void *data, size_t size)
{
    const uint8_t *in = data;
    tx->crc = sf_crc32(tx->crc, data, size);
    while (size--) {
        emit(tx, *in++);
    }
}

void frame_put_u32(frame_tx_t *tx, uint32_t value)
{
    const uint8_t bytes[4] = {(uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16),
                              (uint8_t)(value >> 24)};
    frame_put(tx, bytes, sizeof(bytes));
}

void frame_begin(frame_tx_t *tx, uint8_t *out, uint8_t type, uint8_t tag)
{
    *tx = (frame_tx_t){.out = out, .size = 2, .mark = 1};
    out[0] = FRAME_DELIMITER;
    const uint8_t head[2] = {type, tag};
    frame_put(tx, head, sizeof(head));
}

uint32_t frame_end(frame_tx_t *tx)
{
    frame_put_u32(tx, tx->crc);
    tx->out[tx->mark] = (uint8_t)(tx->size - tx->mark) ^ FRAME_DELIMITER;
    tx->out[tx->size++] = FRAME_DELIMITER;
    return tx->size;
}
