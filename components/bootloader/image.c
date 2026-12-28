#include "components/bootloader/image.h"
#include "components/crc/crc32.h"

bool sf_image_check(const sf_image_slot_t *slot, sf_image_read_t read, void *context,
                    uint32_t *reset)
{
    uint32_t words[16];
    if (!read(context, 0, words, sizeof(words))) {
        return false;
    }
    const uint32_t entry = words[1], length = words[SF_IMAGE_LENGTH_WORD];
    if (words[0] != slot->stack || words[SF_IMAGE_MAGIC_WORD] != SF_IMAGE_MAGIC || length % 4 ||
        length <= SF_IMAGE_VECTORS || length > slot->capacity || !(entry & 1) ||
        entry - slot->base < SF_IMAGE_VECTORS || entry - slot->base >= length) {
        return false;
    }
    const uint32_t expected = words[SF_IMAGE_CRC_WORD];
    uint32_t crc = 0;
    for (uint32_t at = 0; at < length;) {
        uint32_t count = length - at > sizeof(words) ? sizeof(words) : length - at;
        if (!read(context, at, words, count)) {
            return false;
        }
        if (at == 0) {
            words[SF_IMAGE_CRC_WORD] = 0;
        }
        crc = sf_crc32(crc, words, count);
        at += count;
    }
    if (crc != expected) {
        return false;
    }
    *reset = entry;
    return true;
}
