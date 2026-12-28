#include "components/ota/record.h"
#include "components/crc/crc32.h"
#include <stddef.h>

static uint32_t checksum(const sf_ota_record_t *record)
{
    return sf_crc32(0, record, offsetof(sf_ota_record_t, crc));
}

sf_ota_record_t sf_ota_record(uint32_t sequence, uint32_t slot, bool confirmed)
{
    const uint32_t mark = confirmed ? 0 : UINT32_MAX;
    sf_ota_record_t record = {SF_OTA_MAGIC, sequence, slot, 0, mark, mark};
    record.crc = checksum(&record);
    return record;
}

sf_ota_choice_t sf_ota_choose(const sf_ota_record_t records[2])
{
    sf_ota_choice_t choice = {.newest = -1};
    for (int i = 0; i < 2; ++i) {
        const sf_ota_record_t *r = &records[i];
        if (r->magic == SF_OTA_MAGIC && r->slot <= 1 && r->crc == checksum(r) &&
            (choice.newest < 0 || r->sequence > records[choice.newest].sequence)) {
            choice.newest = i;
        }
    }
    if (choice.newest >= 0) {
        const sf_ota_record_t *r = &records[choice.newest];
        /* A word that lost the power while it was programmed counts as changed. */
        const bool tried = r->tried != UINT32_MAX, confirmed = r->confirmed != UINT32_MAX;
        choice.trial = !tried && !confirmed;
        choice.rolled_back = tried && !confirmed;
        choice.slot = r->slot ^ (choice.rolled_back ? 1u : 0u);
    }
    return choice;
}
