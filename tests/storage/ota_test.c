/* Update, confirm and roll back with a power loss at every NOR operation. */
#include "components/ota/ota.h"
#include "components/bootloader/image.h"
#include "components/crc/crc32.h"
#include "components/flash/partitions.h"
#include "components/flash/port.h"
#include "components/flash/testing/fake_nor.h"
#include "components/ota/record.h"
#include <stdio.h>
#include <string.h>

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "line %d: %s\n", __LINE__, #condition);                                \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

enum { NOR = 0x12000000, A = 0x2000, B = 0x5000, SLOT = 0x3000, DATA = 0x8000, STACK = 0x20001000 };

const uint32_t sf_flash_base = NOR;
const struct sf_flash_partition sf_flash_partitions[] = {
    {"main", A, SLOT, SF_FLASH_APP_A},
    {"main_b", B, SLOT, SF_FLASH_APP_B},
    {"otadata", DATA, 0x2000, SF_FLASH_OTA_DATA},
};
const size_t sf_flash_partition_count = 3;

typedef struct {
    uint8_t version;
    bool damaged, abort;
} update_t;

static uint32_t build(uint8_t *out, uint8_t version)
{
    const uint32_t length = 5000 + 4 * version;
    uint32_t words[11] = {STACK, NOR + A + 1025};
    words[SF_IMAGE_MAGIC_WORD] = SF_IMAGE_MAGIC;
    words[SF_IMAGE_LENGTH_WORD] = length;
    memset(out, version, length);
    memcpy(out, words, sizeof(words));
    const uint32_t crc = sf_crc32(0, out, length);
    memcpy(out + 4 * SF_IMAGE_CRC_WORD, &crc, sizeof(crc));
    return length;
}

static bool read_nor(void *context, uint32_t offset, void *data, uint32_t size)
{
    memcpy(data, fake_nor + *(uint32_t *)context + offset, size);
    return true;
}

/* The slot policy of components/bootloader/bootloader.c. storage_test runs the real one. */
static int boot(void *unused)
{
    (void)unused;
    static const sf_image_slot_t slot = {NOR + A, SLOT, STACK};
    sf_ota_record_t records[2];
    memcpy(&records[0], fake_nor + DATA, sizeof(records[0]));
    memcpy(&records[1], fake_nor + DATA + 4096, sizeof(records[1]));
    const sf_ota_choice_t choice = sf_ota_choose(records);
    for (uint32_t i = 0; i < 2; ++i) {
        uint32_t start = choice.slot ^ i ? B : A, reset;
        const bool intact = sf_image_check(&slot, read_nor, &start, &reset);
        if (choice.trial && !i) {
            const uint32_t done = 0;
            sf_flash_port_program(DATA + 4096 * (uint32_t)choice.newest +
                                      (uint32_t)offsetof(sf_ota_record_t, tried),
                                  &done, sizeof(done));
        }
        if (intact) {
            return start == A ? 10 : 11;
        }
    }
    return 1;
}

static int install(void *context)
{
    const update_t *u = context;
    uint8_t image[SLOT];
    const uint32_t size = build(image, u->version);
    sf_flash_handle_t running;
    sf_ota_handle_t update;
    CHECK(sf_flash_open(fake_displacement ? "main_b" : "main", &running) == SF_OK);
    CHECK(sf_flash_erase(running, 0, 4096) == SF_ERR_NOT_SUPPORTED);
    CHECK(sf_ota_begin(SLOT + 1, &update) == SF_ERR_INVALID_ARG);
    CHECK(sf_ota_begin(size, &update) == SF_OK);
    image[2000] ^= u->damaged;
    for (uint32_t at = 0; at < size; at += 333) { /* Unaligned network packets. */
        CHECK(sf_ota_write(update, image + at, size - at < 333 ? size - at : 333) == SF_OK);
    }
    if (u->abort) {
        return sf_ota_abort(update) != SF_OK;
    }
    CHECK(sf_ota_finish(update) == (u->damaged ? SF_ERR_IO : SF_OK));
    return 0;
}

static int state(void *context)
{
    sf_ota_info_t info;
    CHECK(sf_ota_info(&info) == SF_OK);
    CHECK(info.running_slot == (fake_displacement ? 1 : 0) && info.capacity == SLOT);
    if (info.state == SF_OTA_TRIAL) {
        sf_ota_handle_t update;
        CHECK(sf_ota_begin(4096, &update) == SF_ERR_INVALID_STATE);
    }
    return info.state != *(sf_ota_state_t *)context;
}

static int confirm(void *unused)
{
    (void)unused;
    return sf_ota_confirm() != SF_OK;
}

/* The version that BL2 starts, or zero. */
static uint8_t reboot(void)
{
    const int slot = fake_power_cycle(boot, NULL, -1);
    fake_displacement = slot == 11 ? B - A : 0;
    return slot < 10 ? 0 : fake_nor[(slot == 11 ? B : A) + 100];
}

static bool in(sf_ota_state_t value)
{
    return !fake_power_cycle(state, &value, -1);
}

/* The power returns after a cut. One start of an update is allowed, then the
 * previous image must run until another update succeeds. */
static int recover(uint8_t previous)
{
    update_t retry = {.version = 100};
    uint8_t started = reboot();
    if (started != previous) {
        CHECK(in(SF_OTA_TRIAL));
        started = reboot();
    }
    CHECK(started == previous && !in(SF_OTA_TRIAL) && reboot() == previous);
    CHECK(!fake_power_cycle(install, &retry, -1) && in(SF_OTA_PENDING) && reboot() == 100);
    return 0;
}

/* Cut the power at each operation of one step. Leaves the NOR as it was. */
static int interrupt(int (*step)(void *), void *context, uint8_t previous, uint8_t version)
{
    static uint8_t before[FAKE_NOR_SIZE];
    const uint32_t displacement = fake_displacement;
    memcpy(before, fake_nor, sizeof(before));
    bool lost = true;
    for (int cut = 0; lost; ++cut) {
        lost = fake_power_cycle(step, context, cut) == FAKE_POWER_LOST;
        if (lost && step == confirm && reboot() == version && in(SF_OTA_STABLE)) {
            CHECK(reboot() == version); /* A partial confirmation counts. */
        } else if (lost && recover(previous)) {
            fprintf(stderr, "power lost at NOR operation %d\n", cut);
            return 1;
        }
        memcpy(fake_nor, before, sizeof(before));
        fake_displacement = displacement;
    }
    return 0;
}

int main(void)
{
    update_t update = {.version = 2}, damaged = {.version = 90, .damaged = true};
    update_t rejected = {.version = 91, .abort = true};
    fake_nor_reset();
    build(fake_nor + A, 1);
    CHECK(reboot() == 1 && in(SF_OTA_STABLE));
    CHECK(!fake_power_cycle(install, &damaged, -1) && reboot() == 1);

    /* An unconfirmed image runs once. */
    CHECK(!fake_power_cycle(install, &update, -1) && in(SF_OTA_PENDING));
    CHECK(reboot() == 2 && in(SF_OTA_TRIAL));
    CHECK(reboot() == 1 && in(SF_OTA_ROLLED_BACK) && reboot() == 1);

    /* Alternate between the slots. */
    uint8_t running = 1;
    for (update.version = 3; update.version < 6; running = update.version++) {
        CHECK(!interrupt(install, &update, running, update.version));
        CHECK(!fake_power_cycle(install, &update, -1));
        CHECK(!interrupt(boot, NULL, running, update.version));
        CHECK(reboot() == update.version && in(SF_OTA_TRIAL));
        CHECK(!interrupt(confirm, NULL, running, update.version));
        CHECK(!fake_power_cycle(confirm, NULL, -1) && in(SF_OTA_STABLE));
        CHECK(reboot() == update.version && reboot() == update.version);
    }

    /* The confirmed image is damaged. Its record must not start the next one. */
    fake_nor[(fake_displacement ? B : A) + 2000] ^= 1;
    CHECK(reboot() == 4 && in(SF_OTA_ROLLED_BACK));
    CHECK(!interrupt(install, &update, 4, update.version));

    /* Another update replaces a pending one. A rejected image never starts. */
    CHECK(!fake_power_cycle(install, &update, -1) && in(SF_OTA_PENDING));
    CHECK(!interrupt(install, &rejected, 4, 0));
    CHECK(!fake_power_cycle(install, &rejected, -1) && reboot() == 4 && in(SF_OTA_STABLE));
    fake_nor[(fake_displacement ? B : A) + 2000] ^= 1;
    CHECK(!reboot());
    return 0;
}
