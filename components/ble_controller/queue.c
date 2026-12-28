/*
 * SPDX-FileCopyrightText: 2019-2022 SiFli Technologies(Nanjing) Co., Ltd
 * SPDX-License-Identifier: Apache-2.0
 *
 * Adapted from middleware/ipc_queue/common/circular_buf.c. The ROM packs
 * the byte index in bits 31:16 and complements the low half on each wrap.
 */
#include "queue.h"

enum { CAPACITY = sizeof(((sf57_ring_t *)0)->data) };

static bool valid(uint32_t cursor)
{
    return (cursor >> 16) < CAPACITY && ((uint16_t)cursor == 0 || (uint16_t)cursor == UINT16_MAX);
}

static int available(volatile sf57_ring_t *q, uint32_t rd, uint32_t wr)
{
    if (q->capacity != CAPACITY || !valid(rd) || !valid(wr)) {
        return -1;
    }
    int count = (int)(wr >> 16) - (int)(rd >> 16);
    if ((uint16_t)rd != (uint16_t)wr) {
        count += CAPACITY;
    }
    return count < 0 || count > CAPACITY ? -1 : count;
}

static uint32_t next(uint32_t cursor)
{
    if ((cursor >> 16) + 1 == CAPACITY) {
        return (uint16_t)~cursor;
    }
    return cursor + (1u << 16);
}

bool sf57_publish(volatile sf57_ring_t *q, const uint8_t *data, size_t size)
{
    uint32_t rd = q->read, wr = q->write;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    int used = available(q, rd, wr);
    if (used < 0 || !data || !size || size > (size_t)(CAPACITY - used)) {
        return false;
    }
    for (size_t i = 0; i < size; ++i) {
        q->data[wr >> 16] = data[i];
        wr = next(wr);
    }
    __atomic_thread_fence(__ATOMIC_RELEASE);
    q->write = wr;
    return true;
}

int sf57_receive(volatile sf57_ring_t *q, uint8_t *data, size_t capacity)
{
    uint32_t rd = q->read, wr = q->write;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    int used = available(q, rd, wr);
    if (used <= 0) {
        return used;
    }
    if (!data) {
        return -1;
    }
    int count = (size_t)used > capacity ? (int)capacity : used;
    for (int i = 0; i < count; ++i) {
        data[i] = q->data[rd >> 16];
        rd = next(rd);
    }
    __atomic_thread_fence(__ATOMIC_RELEASE);
    q->read = rd;
    return count;
}
