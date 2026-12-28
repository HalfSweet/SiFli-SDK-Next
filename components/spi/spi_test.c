#include "components/spi/spi.h"
#include "ll_spi.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

int main(void)
{
    sf_spi_target_t target;
    const sf_spi_cs_t no_cs = {0};
    struct fake_cs line = {&fake_spi, 29};
    const sf_spi_cs_t cs = {.set = fake_set_cs, .context = &line};
    CHECK(sf_spi_hw_open(&sf_spi_hw1) == SF_OK);
    CHECK(sf_spi_target_init(&target, true, 1000000, 0, cs) == SF_ERR_INVALID_ARG);
    CHECK(sf_spi_target_init(&target, true, 0, 0, no_cs) == SF_ERR_INVALID_ARG);
    CHECK(sf_spi_target_init(&target, true, 100000, 0, no_cs) == SF_ERR_NOT_SUPPORTED);
    CHECK(sf_spi_target_init(&target, true, 24000001, 0, no_cs) == SF_ERR_NOT_SUPPORTED);
    CHECK(sf_spi_target_init(&target, true, 1000000, 4, no_cs) == SF_ERR_INVALID_ARG);

    const uint8_t tx[] = {0, 0xff, 0x80, 1};
    uint8_t rx[sizeof(tx)];
    for (unsigned mode = 0; mode < 4; ++mode) {
        CHECK(sf_spi_target_init(&target, true, 5000000, mode, no_cs) == SF_OK);
        sf_spi_hw_begin(&sf_spi_hw1, &target);
        CHECK(fake_spi.loopback && fake_spi.divider == 10 && fake_spi.mode == mode);
        CHECK(sf_spi_hw_poll(&sf_spi_hw1, tx, rx, sizeof(tx)) == SF_OK);
        CHECK(!memcmp(tx, rx, sizeof(tx)));
        CHECK(sf_spi_hw_finish(&sf_spi_hw1, &target, SF_OK) == SF_OK);
    }
    sf_spi_hw_close(&sf_spi_hw1);
    CHECK(!fake_spi.cs_writes && !fake_spi.CLK_CTRL);

    CHECK(sf_spi_hw_open(&sf_spi_hw1) == SF_OK);
    CHECK(sf_spi_target_init(&target, false, 1000000, 0, no_cs) == SF_ERR_INVALID_ARG);
    CHECK(sf_spi_target_init(&target, false, 1000000, 0, cs) == SF_OK);
    CHECK(fake_spi.cs_writes == 0 && fake_spi.selected == -1);
    const uint32_t failures[] = {0, SPI_STATUS_ROR, SPI_STATUS_TUR, SPI_STATUS_BCE};
    for (size_t i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i) {
        sf_spi_hw_begin(&sf_spi_hw1, &target);
        CHECK(!fake_spi.loopback && fake_spi.selected == line.line);
        fake_spi.status = failures[i];
        sf_err_t expected = i ? SF_ERR_IO : SF_ERR_TIMEOUT;
        CHECK(sf_spi_hw_finish(&sf_spi_hw1, &target, sf_spi_hw_poll(&sf_spi_hw1, tx, NULL, 1)) ==
              expected);
        CHECK(fake_spi.selected == -1 && !fake_spi.enabled && fake_spi.resets == i + 1);
    }
    sf_spi_hw_begin(&sf_spi_hw1, &target);
    fake_spi.suppress_rx = true;
    CHECK(sf_spi_hw_finish(&sf_spi_hw1, &target, sf_spi_hw_poll(&sf_spi_hw1, tx, rx, 1)) ==
          SF_ERR_TIMEOUT);
    fake_spi.suppress_rx = false;
    sf_spi_hw_begin(&sf_spi_hw1, &target);
    CHECK(sf_spi_hw_poll(&sf_spi_hw1, NULL, rx, 1) == SF_OK && rx[0] == 0xff);
    fake_spi.status |= SPI_STATUS_BSY;
    CHECK(sf_spi_hw_finish(&sf_spi_hw1, &target, SF_OK) == SF_ERR_TIMEOUT);
    CHECK(fake_spi.selected == -1);

    sf_spi_hw_close(&sf_spi_hw1);

    CHECK(fake_spi.cs_writes == 2 * fake_spi.assertions);
    CHECK(sf_spi_hw_open(&sf_spi_hw1) == SF_OK);
    CHECK(sf_spi_hw_open(&sf_spi_hw2) == SF_OK);
    CHECK(sf_spi_target_init(&target, true, 24000000, 3, no_cs) == SF_OK);
    sf_spi_hw_begin(&sf_spi_hw2, &target);
    CHECK(!fake_spi.enabled && fake_spi2.enabled && fake_spi2.divider == 2);
    CHECK(sf_spi_hw_poll(&sf_spi_hw2, tx, rx, sizeof(tx)) == SF_OK);
    CHECK(!memcmp(tx, rx, sizeof(tx)));
    sf_spi_hw_error_irq(&sf_spi_hw2, true);
    CHECK(fake_spi2.irq_enabled && !fake_spi.irq_enabled);
    sf_spi_hw_error_irq(&sf_spi_hw2, false);
    CHECK(sf_spi_hw_finish(&sf_spi_hw2, &target, SF_OK) == SF_OK);
    sf_spi_hw_close(&sf_spi_hw2);
    sf_spi_hw_close(&sf_spi_hw1);
    CHECK(!fake_spi2.CLK_CTRL && !fake_spi.CLK_CTRL);
    return 0;
}
