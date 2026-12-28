#include "components/ota/ota.h"
#include "components/bootloader/image.h"
#include "components/flash/partitions.h"
#include "components/ota/record.h"

struct sf_ota {
    sf_flash_handle_t target;
    uint32_t slot, size, done;
};
static struct sf_ota update;

typedef struct {
    sf_flash_handle_t slots[2], data;
    sf_ota_record_t records[2];
    sf_ota_choice_t choice;
    uint32_t running;
} state_t;

static sf_err_t load(state_t *s)
{
    s->slots[0] = sf_flash_find(SF_FLASH_APP_A);
    s->slots[1] = sf_flash_find(SF_FLASH_APP_B);
    s->data = sf_flash_find(SF_FLASH_OTA_DATA);
    if (!s->slots[0] || !s->slots[1] || !s->data) {
        return SF_ERR_NOT_SUPPORTED;
    }
    for (uint32_t i = 0; i < 2; ++i) {
        sf_err_t err =
            sf_flash_read(s->data, i * SF_FLASH_SECTOR_SIZE, &s->records[i], sizeof(s->records[i]));
        if (err != SF_OK) {
            return err;
        }
    }
    s->choice = sf_ota_choose(s->records);
    s->running = sf_flash_is_running(s->slots[1]);
    return SF_OK;
}

static sf_ota_state_t classify(const state_t *s)
{
    if (s->choice.newest < 0) {
        return SF_OTA_STABLE;
    }
    const uint32_t selected = s->records[s->choice.newest].slot;
    if (s->choice.rolled_back) {
        return s->running == selected ? SF_OTA_TRIAL : SF_OTA_ROLLED_BACK;
    }
    if (s->running == selected) {
        return SF_OTA_STABLE;
    }
    return s->choice.trial ? SF_OTA_PENDING : SF_OTA_ROLLED_BACK;
}

/* The deciding record stays intact until the new one is complete. */
static sf_err_t store(const state_t *s, uint32_t slot, bool confirmed)
{
    const int newest = s->choice.newest;
    const uint32_t sector = newest == 0 ? SF_FLASH_SECTOR_SIZE : 0;
    const uint32_t sequence = newest < 0 ? 1 : s->records[newest].sequence + 1;
    const sf_ota_record_t record = sf_ota_record(sequence, slot, confirmed);
    const uint32_t checked = offsetof(sf_ota_record_t, tried);
    sf_err_t err = sf_flash_erase(s->data, sector, SF_FLASH_SECTOR_SIZE);
    if (err == SF_OK) {
        err = sf_flash_write(s->data, sector + checked, &record.tried, sizeof(record) - checked);
    }
    /* The words covered by the CRC come last and make the whole record valid. */
    return err == SF_OK ? sf_flash_write(s->data, sector, &record, checked) : err;
}

sf_err_t sf_ota_info(sf_ota_info_t *out)
{
    state_t s;
    if (!out) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = load(&s);
    if (err == SF_OK) {
        *out = (sf_ota_info_t){classify(&s), s.running, s.slots[1]->size};
    }
    return err;
}

sf_err_t sf_ota_begin(size_t size, sf_ota_handle_t *out)
{
    state_t s;
    if (!out || !size) {
        return SF_ERR_INVALID_ARG;
    }
    if (update.target) {
        return SF_ERR_BUSY;
    }
    sf_err_t err = load(&s);
    if (err != SF_OK) {
        return err;
    }
    if (classify(&s) == SF_OTA_TRIAL) {
        return SF_ERR_INVALID_STATE;
    }
    const uint32_t slot = s.running ^ 1u;
    if (size > s.slots[slot]->size) {
        return SF_ERR_INVALID_ARG;
    }
    /* An older record can still select the target slot: a pending update, or a
     * confirmed one that BL2 found damaged. It must not start what this update
     * writes before the check, so select the running slot first. */
    if (s.choice.slot != s.running) {
        err = store(&s, s.running, true);
        if (err != SF_OK) {
            return err;
        }
    }
    update = (struct sf_ota){s.slots[slot], slot, (uint32_t)size, 0};
    *out = &update;
    return SF_OK;
}

static bool active(sf_ota_handle_t handle)
{
    return handle == &update && update.target;
}

sf_err_t sf_ota_write(sf_ota_handle_t handle, const void *data, size_t size)
{
    if (!active(handle) || (size && !data) || size > update.size - update.done) {
        return SF_ERR_INVALID_ARG;
    }
    const uint8_t *in = data;
    while (size) {
        const uint32_t used = update.done % SF_FLASH_SECTOR_SIZE;
        uint32_t count = SF_FLASH_SECTOR_SIZE - used;
        if (count > size) {
            count = (uint32_t)size;
        }
        sf_err_t err = SF_OK;
        if (!used) {
            err = sf_flash_erase(update.target, update.done, SF_FLASH_SECTOR_SIZE);
        }
        if (err == SF_OK) {
            err = sf_flash_write(update.target, update.done, in, count);
        }
        if (err != SF_OK) {
            return err;
        }
        update.done += count;
        in += count;
        size -= count;
    }
    return SF_OK;
}

static bool read_target(void *context, uint32_t offset, void *data, uint32_t size)
{
    return sf_flash_read(context, offset, data, size) == SF_OK;
}

static sf_err_t publish(void)
{
    state_t s;
    uint32_t reset;
    sf_err_t err = load(&s);
    if (err != SF_OK) {
        return err;
    }
    /* BL2 requires the same link address and initial stack in both slots. */
    sf_image_slot_t slot = {.base = sf_flash_base + s.slots[0]->offset,
                            .capacity = update.target->size};
    err = sf_flash_read(s.slots[s.running], 0, &slot.stack, sizeof(slot.stack));
    if (err != SF_OK) {
        return err;
    }
    if (update.done != update.size ||
        !sf_image_check(&slot, read_target, (void *)update.target, &reset)) {
        return SF_ERR_IO;
    }
    return store(&s, update.slot, false);
}

sf_err_t sf_ota_finish(sf_ota_handle_t handle)
{
    if (!active(handle)) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = publish();
    update.target = NULL;
    return err;
}

sf_err_t sf_ota_abort(sf_ota_handle_t handle)
{
    if (!active(handle)) {
        return SF_ERR_INVALID_ARG;
    }
    /* BL2 must not find an intact image that the application rejected. */
    sf_err_t err = update.done ? sf_flash_erase(update.target, 0, SF_FLASH_SECTOR_SIZE) : SF_OK;
    update.target = NULL;
    return err;
}

sf_err_t sf_ota_confirm(void)
{
    state_t s;
    sf_err_t err = load(&s);
    if (err != SF_OK || classify(&s) != SF_OTA_TRIAL) {
        return err;
    }
    const uint32_t done = 0;
    return sf_flash_write(s.data,
                          (uint32_t)s.choice.newest * SF_FLASH_SECTOR_SIZE +
                              (uint32_t)offsetof(sf_ota_record_t, confirmed),
                          &done, sizeof(done));
}
