/* Cut the power at every NOR operation of a workload that fills the store. */
#include "components/nvs/nvs.h"
#include "components/flash/partitions.h"
#include "components/flash/testing/fake_nor.h"
#include <stdio.h>
#include <string.h>

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "line %d: %s\n", __LINE__, #condition);                                \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

const uint32_t sf_flash_base = 0x12000000;
const struct sf_flash_partition sf_flash_partitions[] = {
    {"boot", 0, 0x1000, SF_FLASH_SYSTEM},
    {"nvs", 0x1000, 0x3000, SF_FLASH_DATA},
};
const size_t sf_flash_partition_count = 2;

enum { ROUNDS = 70 };

static size_t value(uint8_t *out, uint32_t round)
{
    size_t size = 200 + round * 7 % 150;
    memset(out, (int)round, size);
    return size;
}

/* The boot sector is outside the store. It records the last completed round. */
static uint8_t *durable(void)
{
    return fake_nor;
}

static int workload(void *unused)
{
    (void)unused;
    sf_nvs_handle_t store;
    uint8_t data[400];
    CHECK(sf_nvs_open("nvs", &store) == SF_OK);
    CHECK(sf_nvs_set(store, "bond/one", "permanent", 9) == SF_OK);
    for (uint32_t round = 1; round < ROUNDS; ++round) {
        CHECK(sf_nvs_set(store, "setting", data, value(data, round)) == SF_OK);
        *durable() = (uint8_t)round;
        CHECK(sf_nvs_set(store, "temporary", &round, sizeof(round)) == SF_OK);
        CHECK(sf_nvs_erase(store, "temporary") == SF_OK);
    }
    return 0;
}

/* After any interruption: the previous or the new value, and a usable store. */
static int recover(void *unused)
{
    (void)unused;
    sf_nvs_handle_t store;
    uint8_t data[400], expected[400];
    size_t size = 0;
    CHECK(sf_nvs_open("nvs", &store) == SF_OK);
    sf_err_t err = sf_nvs_get(store, "setting", data, sizeof(data), &size);
    CHECK(err == SF_OK || (err == SF_ERR_NOT_FOUND && !*durable()));
    if (err == SF_OK) {
        CHECK(size == value(expected, data[0]) && !memcmp(data, expected, size));
        CHECK(data[0] == *durable() || data[0] == *durable() + 1);
        CHECK(sf_nvs_get(store, "bond/one", data, sizeof(data), &size) == SF_OK && size == 9);
        CHECK(!memcmp(data, "permanent", 9));
    }
    CHECK(sf_nvs_set(store, "after", "ok", 2) == SF_OK);
    CHECK(sf_nvs_get(store, "after", data, sizeof(data), &size) == SF_OK && size == 2);

    char key[SF_NVS_KEY_MAX + 1];
    uint32_t cursor = 0, found = 0;
    while ((err = sf_nvs_next(store, &cursor, key, data, sizeof(data), &size)) == SF_OK) {
        found += !strcmp(key, "after");
    }
    CHECK(err == SF_ERR_NOT_FOUND && found == 1);
    return 0;
}

static int limits(void *unused)
{
    (void)unused;
    static uint8_t data[SF_NVS_VALUE_MAX + 1];
    sf_flash_handle_t boot;
    sf_nvs_handle_t store;
    size_t size;
    CHECK(sf_flash_open("missing", &boot) == SF_ERR_NOT_FOUND);
    CHECK(sf_flash_open("boot", &boot) == SF_OK);
    CHECK(sf_flash_erase(boot, 0, 4096) == SF_ERR_NOT_SUPPORTED);
    CHECK(sf_flash_read(boot, 4095, data, 2) == SF_ERR_INVALID_ARG);
    CHECK(sf_nvs_open("boot", &store) == SF_ERR_NOT_SUPPORTED);
    CHECK(sf_nvs_open("nvs", &store) == SF_OK);
    CHECK(sf_nvs_set(store, "k", data, sizeof(data)) == SF_ERR_INVALID_ARG);
    for (char key[] = "a"; key[0] < 'd'; ++key[0]) {
        CHECK(sf_nvs_set(store, key, data, SF_NVS_VALUE_MAX) == SF_OK);
    }
    CHECK(sf_nvs_set(store, "d", data, SF_NVS_VALUE_MAX) == SF_ERR_NO_MEM);
    CHECK(sf_nvs_get(store, "c", data, 1, &size) == SF_ERR_NO_MEM && size == SF_NVS_VALUE_MAX);
    CHECK(sf_nvs_get(store, "d", data, 1, NULL) == SF_ERR_NOT_FOUND);
    return 0;
}

int main(void)
{
    bool complete = false;
    fake_nor_reset();
    CHECK(!fake_power_cycle(limits, NULL, -1));
    for (int cut = 0; !complete; ++cut) {
        fake_nor_reset();
        *durable() = 0;
        int status = fake_power_cycle(workload, NULL, cut);
        CHECK(status == 0 || status == FAKE_POWER_LOST);
        complete = !status;
        /* Lose the power again while the store writes behind the damage. */
        status = fake_power_cycle(recover, NULL, cut % 8);
        CHECK(status == 0 || status == FAKE_POWER_LOST);
        if (fake_power_cycle(recover, NULL, -1)) {
            fprintf(stderr, "power lost at NOR operation %d\n", cut);
            return 1;
        }
        if (complete) {
            CHECK(cut > 500); /* The workload moves between sectors several times. */
            printf("%d operations\n", cut);
        }
    }
    return 0;
}
