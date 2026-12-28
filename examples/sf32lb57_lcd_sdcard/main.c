#include "components/boards/sf32lb57-lcd/runner.h"
#include "components/boards/sf32lb57-lcd/sdcard.h"
#include "components/crc/crc.h"
#include "components/runtime/api.h"
#include <stdio.h>

static uint8_t sector[SF_SDCARD_SECTOR_SIZE];

int sf_app_main(void)
{
    sf_sdcard_handle_t card;
    sf_err_t err = sf32lb57_lcd_sdcard_open(&card);
    if (err != SF_OK) {
        return err;
    }
    sf_sdcard_info_t info;
    err = sf_sdcard_info(card, &info);
    if (err == SF_OK) {
        err = sf_sdcard_read(card, 0, sector, 1);
    }
    sf_err_t closed = sf32lb57_lcd_sdcard_close(card);
    if (err != SF_OK || closed != SF_OK) {
        return err != SF_OK ? err : closed;
    }

    /* Report a checksum only. The example never writes to the card. */
    uint32_t crc;
    err = sf_crc_compute(SF_CRC_32_ISO_HDLC, sector, sizeof(sector), &crc);
    if (err != SF_OK) {
        return err;
    }
    char text[80];
    int n = snprintf(text, sizeof(text), "SD %lu MiB, %lu Hz, sector 0 CRC32 %08lx\r\n",
                     (unsigned long)(info.sector_count / 2048), (unsigned long)info.clock_hz,
                     (unsigned long)crc);
    if (n < 0 || (size_t)n >= sizeof(text)) {
        return SF_ERR_IO;
    }
    return sf_uart_write(sf32lb57_lcd_runner_console(), text, (size_t)n, 50);
}
