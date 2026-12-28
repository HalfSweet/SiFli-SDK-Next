#include "components/boards/sf32lb57-lcd/runner.h"
#include "components/bootloader/image.h"
#include "components/cmsis/cm33.h"
#include "components/littlefs/littlefs.h"
#include "components/nvs/nvs.h"
#include "components/ota/ota.h"
#include "components/runtime/api.h"
#include <stdio.h>

/* Keep one counter in the settings and the same value in a file. */
static int count_boot(uint32_t *boots)
{
    static lfs_t files;
    static uint32_t block[SF_LITTLEFS_CACHE_SIZE / 4];
    static const struct lfs_file_config buffer = {.buffer = block};
    const struct lfs_config *config;
    sf_nvs_handle_t settings;
    lfs_file_t file;

    *boots = 0;
    sf_err_t err = sf_nvs_open("nvs", &settings);
    if (err == SF_OK) {
        err = sf_nvs_get(settings, "boots", boots, sizeof(*boots), NULL);
    }
    if (err != SF_OK && err != SF_ERR_NOT_FOUND) {
        return err;
    }
    ++*boots;
    err = sf_nvs_set(settings, "boots", boots, sizeof(*boots));
    if (err == SF_OK) {
        err = sf_littlefs_open("files", &config);
    }
    if (err != SF_OK) {
        return err;
    }
    if (lfs_mount(&files, config) && (lfs_format(&files, config) || lfs_mount(&files, config))) {
        return SF_ERR_IO;
    }
    if (lfs_file_opencfg(&files, &file, "boots", LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC,
                         &buffer)) {
        return SF_ERR_IO;
    }
    const lfs_ssize_t written = lfs_file_write(&files, &file, boots, sizeof(*boots));
    return lfs_file_close(&files, &file) || written != sizeof(*boots) ? SF_ERR_IO : SF_OK;
}

/* A product receives app.bin in parts over its own transport and checks where it
 * comes from. This example installs a copy of the running image instead. */
static int install_copy(void)
{
    const uint32_t *image = (const uint32_t *)(uintptr_t)SCB->VTOR;
    const uint32_t size = image[SF_IMAGE_LENGTH_WORD];
    sf_ota_handle_t update;
    sf_err_t err = sf_ota_begin(size, &update);
    if (err != SF_OK) {
        return err;
    }
    err = sf_ota_write(update, image, size);
    if (err != SF_OK) {
        sf_ota_abort(update);
        return err;
    }
    return sf_ota_finish(update);
}

int sf_app_main(void)
{
    static const char *const names[] = {"stable", "pending", "trial", "rolled back"};
    uint32_t boots;
    sf_ota_info_t info;
    int err = count_boot(&boots);
    if (err == SF_OK) {
        err = sf_ota_info(&info);
    }
    if (err != SF_OK) {
        return err;
    }
    char text[64];
    const int n = snprintf(text, sizeof(text), "Boot %lu, slot %lu, %s\r\n", (unsigned long)boots,
                           (unsigned long)info.running_slot, names[info.state]);
    err = sf_uart_write(sf32lb57_lcd_runner_console(), text, (size_t)n, 50);
    if (err != SF_OK) {
        return err;
    }
    /* Confirm only after the application has passed its own checks. */
    if (info.state == SF_OTA_TRIAL) {
        return sf_ota_confirm();
    }
    return boots == 1 ? install_copy() : SF_OK;
}
