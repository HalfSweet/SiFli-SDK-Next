#ifndef SF_IMAGE_H
#define SF_IMAGE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* tools/pack.py seals every XIP application in reserved Cortex-M vector words.
 * The CRC-32/ISO-HDLC covers the image with its own word as zero. At the end of
 * the image it would give all files of one length the same CRC-32, and sftool
 * skips a file whose CRC-32 matches the NOR. */
enum {
    SF_IMAGE_MAGIC = 0x31494653, /* "SFI1" */
    SF_IMAGE_VECTORS = 1024,
    SF_IMAGE_MAGIC_WORD = 8,
    SF_IMAGE_LENGTH_WORD = 9,
    SF_IMAGE_CRC_WORD = 10,
};

typedef struct {
    uint32_t base;     /* CPU address the image is linked at. */
    uint32_t capacity; /* Partition size. */
    uint32_t stack;    /* Initial MSP required by the boot layout. */
} sf_image_slot_t;

/* Copy size bytes, at most 64, from an offset in the stored image. Both are
 * multiples of four and data is word-aligned. */
typedef bool (*sf_image_read_t)(void *context, uint32_t offset, void *data, uint32_t size);

/* Check the vectors, the length and the CRC. reset receives the entry point. */
bool sf_image_check(const sf_image_slot_t *slot, sf_image_read_t read, void *context,
                    uint32_t *reset);

#ifdef __cplusplus
}
#endif

#endif
