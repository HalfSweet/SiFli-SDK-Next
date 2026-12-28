#include "components/ftab/ftab.h"
#include "components/ftab/wire_format.h"

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | ((uint32_t)le16(p + 2) << 16);
}

static bool valid_span(uint32_t base, uint32_t size)
{
    return size && size - 1 <= UINT32_MAX - base;
}

bool sf_ftab_read_image(const void *data, size_t size, uint32_t table_address,
                        sf_ftab_image_t image, sf_ftab_info_t *info)
{
    const uint8_t *table = data;
    if (!table || !info || size < FTAB_SIZE || le32(table + FTAB_MAGIC_OFFSET) != FTAB_MAGIC) {
        return false;
    }
    const uint8_t *self = table + FTAB_TABLE_PART;
    uint32_t capacity = le32(self + FTAB_PART_CAPACITY);
    if (le32(self + FTAB_PART_BASE) != table_address || capacity < FTAB_SIZE ||
        !valid_span(table_address, capacity)) {
        return false;
    }

    uint32_t slot, index, offset;
    switch (image) {
    case SF_FTAB_BOOTLOADER:
        slot = FTAB_BOOTLOADER_PART;
        index = FTAB_BOOTLOADER_INDEX;
        offset = FTAB_BOOTLOADER_IMAGE;
        break;
    case SF_FTAB_HCPU:
        slot = FTAB_HCPU_PART;
        index = FTAB_HCPU_INDEX;
        offset = FTAB_HCPU_IMAGE;
        break;
    default:
        return false;
    }

    /* Validate the ROM pointer, then read only at the known in-buffer offset. */
    const uint8_t *part = table + slot;
    const uint8_t *header = table + offset;
    if (le32(table + index) != table_address + offset || le32(part + FTAB_PART_FLAGS) != 0 ||
        le16(header + FTAB_IMAGE_BLOCK_SIZE) != FTAB_BLOCK_SIZE ||
        le16(header + FTAB_IMAGE_FLAGS) != FTAB_AUTO) {
        return false;
    }
    sf_ftab_info_t result = {
        .base = le32(part + FTAB_PART_BASE),
        .capacity = le32(part + FTAB_PART_CAPACITY),
        .exec_base = le32(part + FTAB_PART_EXEC_BASE),
        .length = le32(header + FTAB_IMAGE_LENGTH),
    };
    if (!valid_span(result.base, result.capacity) ||
        !valid_span(result.exec_base, result.capacity) || result.length == 0 ||
        result.length > result.capacity) {
        return false;
    }
    *info = result;
    return true;
}
