#include "components/cmsis/cm33.h"
#include "components/runtime/api.h"
#include "components/sdcard/sdcard.h"

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x))                                                                                  \
            return __LINE__;                                                                       \
    } while (0)

enum {
    NORMAL,
    NO_CARD,
    ECHO,
    BAD_INDEX,
    CRC,
    DATA_TIMEOUT,
    WRITE_REJECT,
    SDSC,
    PROTECTED,
    LATE_CRC,
    LATE_TIMEOUT
};
volatile uint32_t inject;
static uint8_t scratch[1026];

static int exercise(const sf_sdmmc_controller_t *host)
{
    sf_sdcard_handle_t card = NULL, other = NULL;
    sf_sdcard_config_t config = {.clock_hz = 17000000, .bus_width = 4};
    sf_sdcard_info_t info;
    CHECK(sf_sdcard_open(NULL, &config, &card) == SF_ERR_INVALID_ARG);
    inject = NO_CARD;
    CHECK(sf_sdcard_open(host, &config, &card) == SF_ERR_TIMEOUT && !card);
    inject = ECHO;
    CHECK(sf_sdcard_open(host, &config, &card) == SF_ERR_NOT_SUPPORTED && !card);
    inject = BAD_INDEX;
    CHECK(sf_sdcard_open(host, &config, &card) == SF_ERR_IO && !card);
    inject = NORMAL;
    CHECK(sf_sdcard_open(host, &config, &card) == SF_OK);
    CHECK(sf_sdcard_open(host, &config, &other) == SF_ERR_BUSY && !other);
    CHECK(sf_sdcard_info(card, &info) == SF_OK && info.clock_hz == 16000000 && info.high_capacity &&
          info.sector_count == (UINT64_C(1) << 32));
    CHECK(sf_sdcard_read(card, 0, scratch, 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_sdcard_read(card, UINT32_MAX, scratch, 2) == SF_ERR_INVALID_ARG);
    CHECK(sf_sdcard_write(card, 0, NULL, 1) == SF_ERR_INVALID_ARG);
    scratch[0] = 0x32;
    scratch[1025] = 0x52;
    CHECK(sf_sdcard_read(card, 3, scratch + 1, 2) == SF_OK);
    CHECK(scratch[0] == 0x32 && scratch[1025] == 0x52);
    for (unsigned i = 0; i < 1024; ++i) {
        CHECK(scratch[i + 1] == (uint8_t)(i + 3 + i / 512));
    }
    CHECK(sf_sdcard_write(card, 9, scratch + 1, 2) == SF_OK);
    inject = CRC;
    CHECK(sf_sdcard_read(card, 3, scratch, 1) == SF_ERR_IO);
    CHECK(sf_sdcard_read(card, 3, scratch, 1) == SF_ERR_INVALID_STATE);
    CHECK(sf_sdcard_close(card) == SF_OK);
    CHECK(sf_sdcard_close(card) == SF_ERR_INVALID_STATE);

    config.bus_width = 1;
    inject = SDSC;
    CHECK(sf_sdcard_open(host, &config, &card) == SF_OK);
    CHECK(sf_sdcard_info(card, &info) == SF_OK && info.sector_count == 131072 &&
          !info.high_capacity);
    CHECK(sf_sdcard_read(card, 131072, scratch, 1) == SF_ERR_INVALID_ARG);
    CHECK(sf_sdcard_read(card, 7, scratch, 1) == SF_OK && scratch[0] == 7);
    inject = DATA_TIMEOUT;
    CHECK(sf_sdcard_read(card, 7, scratch, 1) == SF_ERR_TIMEOUT);
    CHECK(sf_sdcard_close(card) == SF_OK);

    /* A block can report DATA_DONE while the host still owns the data
     * lines. A fault observed during that interval invalidates the session. */
    inject = LATE_CRC;
    CHECK(sf_sdcard_open(host, &config, &card) == SF_OK);
    CHECK(sf_sdcard_read(card, 6, scratch, 1) == SF_ERR_IO);
    CHECK(sf_sdcard_read(card, 7, scratch, 1) == SF_ERR_INVALID_STATE);
    CHECK(sf_sdcard_close(card) == SF_OK);

    inject = LATE_TIMEOUT;
    CHECK(sf_sdcard_open(host, &config, &card) == SF_OK);
    CHECK(sf_sdcard_write(card, 8, scratch, 1) == SF_ERR_TIMEOUT);
    CHECK(sf_sdcard_close(card) == SF_OK);

    inject = PROTECTED;
    CHECK(sf_sdcard_open(host, &config, &card) == SF_OK);
    CHECK(sf_sdcard_write(card, 1, scratch, 1) == SF_ERR_NOT_SUPPORTED);
    CHECK(sf_sdcard_close(card) == SF_OK);

    inject = NORMAL;
    CHECK(sf_sdcard_open(host, &config, &card) == SF_OK);
    inject = WRITE_REJECT;
    CHECK(sf_sdcard_write(card, 2, scratch, 1) == SF_ERR_IO);
    CHECK(sf_sdcard_close(card) == SF_OK);
    return 0;
}

int sf_app_main(void)
{
    int err = exercise(&sf_sdmmc1);
#ifdef SF32LB57X
    if (!err) {
        err = exercise(&sf_sdmmc2);
    }
#endif
    return err;
}
