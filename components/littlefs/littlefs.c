#include "components/littlefs/littlefs.h"
#include "components/driver/port.h"
#include "components/flash/flash.h"

static struct {
    sf_driver_port_t port;
    sf_flash_handle_t flash;
    uint32_t read[SF_LITTLEFS_CACHE_SIZE / 4], program[SF_LITTLEFS_CACHE_SIZE / 4], lookahead[8];
} fs;

static int read_block(const struct lfs_config *config, lfs_block_t block, lfs_off_t offset,
                      void *data, lfs_size_t size)
{
    return sf_flash_read(fs.flash, block * config->block_size + offset, data, size) == SF_OK
               ? 0
               : LFS_ERR_IO;
}

/* LFS_ERR_CORRUPT makes littlefs move the data to another block. */
static int program_block(const struct lfs_config *config, lfs_block_t block, lfs_off_t offset,
                         const void *data, lfs_size_t size)
{
    return sf_flash_write(fs.flash, block * config->block_size + offset, data, size) == SF_OK
               ? 0
               : LFS_ERR_CORRUPT;
}

static int erase_block(const struct lfs_config *config, lfs_block_t block)
{
    return sf_flash_erase(fs.flash, block * config->block_size, config->block_size) == SF_OK
               ? 0
               : LFS_ERR_CORRUPT;
}

static int sync_blocks(const struct lfs_config *config)
{
    (void)config; /* Every write completes before it returns. */
    return 0;
}

static int lock(const struct lfs_config *config)
{
    (void)config;
    return sf_driver_port_lock(&fs.port, SF_DRIVER_MAX_WAIT_MS) == SF_OK ? 0 : LFS_ERR_IO;
}

static int unlock(const struct lfs_config *config)
{
    (void)config;
    sf_driver_port_unlock(&fs.port);
    return 0;
}

static struct lfs_config configuration = {
    .read = read_block,
    .prog = program_block,
    .erase = erase_block,
    .sync = sync_blocks,
    .lock = lock,
    .unlock = unlock,
    .read_size = 16,
    .prog_size = 16,
    .block_size = SF_FLASH_SECTOR_SIZE,
    .block_cycles = 500,
    .cache_size = SF_LITTLEFS_CACHE_SIZE,
    .lookahead_size = sizeof(fs.lookahead),
    .read_buffer = fs.read,
    .prog_buffer = fs.program,
    .lookahead_buffer = fs.lookahead,
};

sf_err_t sf_littlefs_open(const char *partition, const struct lfs_config **out)
{
    sf_flash_handle_t flash;
    sf_flash_info_t info;
    if (!out) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_flash_open(partition, &flash);
    if (err == SF_OK) {
        err = sf_flash_info(flash, &info);
    }
    if (err != SF_OK) {
        return err;
    }
    if (!fs.flash) {
        if (!info.writable || info.size < 2 * SF_FLASH_SECTOR_SIZE) {
            return SF_ERR_NOT_SUPPORTED;
        }
        err = sf_driver_port_claim(&fs.port, 0);
        if (err != SF_OK) {
            return err;
        }
        configuration.block_count = info.size / SF_FLASH_SECTOR_SIZE;
        fs.flash = flash;
    } else if (fs.flash != flash) {
        return SF_ERR_BUSY;
    }
    *out = &configuration;
    return SF_OK;
}
