#ifndef SF_OTA_RECORD_H
#define SF_OTA_RECORD_H

#include <stdbool.h>
#include <stdint.h>

/* Shared by BL2 and the update API. Each of the two otadata sectors starts with
 * one record. A new record goes to the sector that does not hold the deciding
 * one. For an update, the last two words stay erased and are programmed later,
 * each exactly once. */
typedef struct {
    uint32_t magic;
    uint32_t sequence; /* The valid record with the highest sequence decides. */
    uint32_t slot;     /* 0 selects the factory slot, 1 the ota slot. */
    uint32_t crc;      /* Of the three words above. */
    uint32_t tried;    /* Changed by BL2 before the first start. */
    uint32_t confirmed;
} sf_ota_record_t;

enum { SF_OTA_MAGIC = 0x31544f53 /* "SOT1" */ };

typedef struct {
    int newest;    /* Sector of the deciding record, or -1. */
    uint32_t slot; /* Preferred slot after applying a rollback. */
    bool trial;    /* Mark the record as tried before starting its slot. */
    bool rolled_back;
} sf_ota_choice_t;

sf_ota_choice_t sf_ota_choose(const sf_ota_record_t records[2]);
/* A confirmed record selects its slot without a trial. */
sf_ota_record_t sf_ota_record(uint32_t sequence, uint32_t slot, bool confirmed);

#endif
