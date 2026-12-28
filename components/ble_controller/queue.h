#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* SiFli IPC queue ABI, 32-bit bus addresses with per-core aliases.
 * Ignore the peer's pointers for actual accesses. Data is always inline. */
typedef struct {
    uint32_t reader, writer;
    uint32_t read, write;
    uint32_t capacity;
    uint8_t data[492];
} sf57_ring_t;

_Static_assert(sizeof(sf57_ring_t) == 512 && offsetof(sf57_ring_t, data) == 20, "ROM queue ABI");

bool sf57_publish(volatile sf57_ring_t *q, const uint8_t *data, size_t size);
int sf57_receive(volatile sf57_ring_t *q, uint8_t *data, size_t capacity);
