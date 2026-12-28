#include "components/flash/flash.h"
#include "components/driver/port.h"
#include "components/flash/partitions.h"
#include "components/flash/port.h"
#include <string.h>

static sf_driver_port_t nor;
static uint32_t words[SF_FLASH_CHUNK / 4]; /* Protected by nor. */

static sf_err_t claim(void)
{
    return nor.mutex.initialized ? SF_OK : sf_driver_port_claim(&nor, 2);
}

sf_err_t sf_flash_open(const char *name, sf_flash_handle_t *out)
{
    if (!name || !out) {
        return SF_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < sf_flash_partition_count; ++i) {
        if (!strcmp(sf_flash_partitions[i].name, name)) {
            sf_err_t err = claim();
            if (err == SF_OK) {
                *out = &sf_flash_partitions[i];
            }
            return err;
        }
    }
    return SF_ERR_NOT_FOUND;
}

sf_flash_handle_t sf_flash_find(sf_flash_role_t role)
{
    for (size_t i = 0; i < sf_flash_partition_count; ++i) {
        if (sf_flash_partitions[i].role == role) {
            return claim() == SF_OK ? &sf_flash_partitions[i] : NULL;
        }
    }
    return NULL;
}

bool sf_flash_is_running(sf_flash_handle_t partition)
{
    sf_flash_role_t running = sf_flash_port_displacement() ? SF_FLASH_APP_B : SF_FLASH_APP_A;
    return partition->role == running;
}

static bool writable(sf_flash_handle_t partition)
{
    switch (partition->role) {
    case SF_FLASH_DATA:
    case SF_FLASH_OTA_DATA:
        return true;
    case SF_FLASH_APP_A:
    case SF_FLASH_APP_B:
        return !sf_flash_is_running(partition);
    default:
        return false;
    }
}

sf_err_t sf_flash_info(sf_flash_handle_t partition, sf_flash_info_t *out)
{
    if (!partition || !out) {
        return SF_ERR_INVALID_ARG;
    }
    *out = (sf_flash_info_t){partition->offset, partition->size, writable(partition)};
    return SF_OK;
}

static sf_err_t begin(sf_flash_handle_t partition, uint32_t offset, size_t size, bool change)
{
    if (!partition || offset > partition->size || size > partition->size - offset) {
        return SF_ERR_INVALID_ARG;
    }
    if (change && !writable(partition)) {
        return SF_ERR_NOT_SUPPORTED;
    }
    return sf_driver_port_lock(&nor, SF_DRIVER_MAX_WAIT_MS);
}

sf_err_t sf_flash_read(sf_flash_handle_t partition, uint32_t offset, void *data, size_t size)
{
    if (size && !data) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = begin(partition, offset, size, false);
    if (err != SF_OK) {
        return err;
    }
    uint8_t *out = data;
    uint32_t at = partition->offset + offset;
    while (size) {
        uint32_t skip = at % SF_FLASH_CHUNK;
        size_t count = SF_FLASH_CHUNK - skip;
        if (count > size) {
            count = size;
        }
        sf_flash_port_read(at - skip, words, SF_FLASH_CHUNK);
        memcpy(out, (uint8_t *)words + skip, count);
        at += count;
        out += count;
        size -= count;
    }
    sf_driver_port_unlock(&nor);
    return err;
}

/* Surrounding bytes are programmed as 0xff, which leaves their bits alone. */
static sf_err_t program(uint32_t at, const uint8_t *in, uint32_t count)
{
    const uint32_t chunk = at - at % SF_FLASH_CHUNK, skip = at % SF_FLASH_CHUNK;
    memset(words, 0xff, sizeof(words));
    memcpy((uint8_t *)words + skip, in, count);
    const uint32_t first = skip / 4, last = (skip + count + 3) / 4;
    sf_flash_port_program(chunk + first * 4, words + first, (last - first) * 4);
    sf_flash_port_read(chunk, words, SF_FLASH_CHUNK);
    return memcmp((uint8_t *)words + skip, in, count) ? SF_ERR_IO : SF_OK;
}

sf_err_t sf_flash_write(sf_flash_handle_t partition, uint32_t offset, const void *data, size_t size)
{
    if (size && !data) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = begin(partition, offset, size, true);
    if (err != SF_OK) {
        return err;
    }
    const uint8_t *in = data;
    const uint32_t start = partition->offset + offset;
    for (uint32_t at = start; size && err == SF_OK;) {
        uint32_t count = SF_FLASH_CHUNK - at % SF_FLASH_CHUNK;
        if (count > size) {
            count = (uint32_t)size;
        }
        err = program(at, in, count);
        sf_flash_port_invalidate(sf_flash_base + at, count);
        at += count;
        in += count;
        size -= count;
    }
    sf_driver_port_unlock(&nor);
    return err;
}

static sf_err_t erase_sector(uint32_t at)
{
    sf_flash_port_erase(at);
    sf_flash_port_invalidate(sf_flash_base + at, SF_FLASH_SECTOR_SIZE);
    for (uint32_t i = 0; i < SF_FLASH_SECTOR_SIZE; i += SF_FLASH_CHUNK) {
        sf_flash_port_read(at + i, words, SF_FLASH_CHUNK);
        for (unsigned n = 0; n < SF_FLASH_CHUNK / 4; ++n) {
            if (words[n] != UINT32_MAX) {
                return SF_ERR_IO;
            }
        }
    }
    return SF_OK;
}

sf_err_t sf_flash_erase(sf_flash_handle_t partition, uint32_t offset, size_t size)
{
    if (offset % SF_FLASH_SECTOR_SIZE || size % SF_FLASH_SECTOR_SIZE) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = begin(partition, offset, size, true);
    if (err != SF_OK) {
        return err;
    }
    for (uint32_t i = 0; i < size && err == SF_OK; i += SF_FLASH_SECTOR_SIZE) {
        err = erase_sector(partition->offset + offset + i);
    }
    sf_driver_port_unlock(&nor);
    return err;
}
