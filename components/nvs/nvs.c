#include "components/nvs/nvs.h"
#include "components/crc/crc32.h"
#include "components/driver/port.h"
#include "components/flash/flash.h"
#include <string.h>

/* Sector: header, then entries in write order. The last valid entry for a key
 * wins. The header of a new sector is written after its contents, which makes
 * the move atomic. */
typedef struct {
    uint32_t magic, sequence, format, crc;
} header_t;

typedef struct {
    uint16_t size; /* Of the value. */
    uint8_t key_size, kind;
    uint32_t crc; /* First word, key and value. */
} entry_t;

enum {
    MAGIC = 0x53564e53, /* "SNVS" */
    FORMAT = 1,
    VALUE = 0x5a,
    TOMBSTONE = 0xa5,
    END = SF_FLASH_SECTOR_SIZE,
};
_Static_assert(sizeof(header_t) == 16 && sizeof(entry_t) == 8, "on-flash format");
_Static_assert(END - sizeof(header_t) == SF_NVS_CAPACITY, "public capacity");

struct sf_nvs {
    sf_driver_port_t port;
    sf_flash_handle_t flash;
    uint32_t sectors;
    uint32_t base;     /* Active sector. */
    uint32_t sequence; /* Zero until the first write. */
    uint32_t end;      /* Next free byte. */
};
static struct sf_nvs instance;
/* The active sector up to end. Each call reads it once and searches this copy,
 * because finding the live entries compares all of them. Protected by port. */
static uint8_t sector[END];

typedef struct {
    uint32_t at, next;
    entry_t head;
    const uint8_t *key; /* In the copy. The value follows. */
} found_t;

static uint32_t entry_size(size_t key, size_t value)
{
    return (uint32_t)((sizeof(entry_t) + key + value + 3) & ~(size_t)3);
}

/* Decode the entry at an offset. False means that nothing usable follows. */
static bool decode(sf_nvs_handle_t s, uint32_t at, found_t *e)
{
    if (at > s->end - sizeof(entry_t)) {
        return false;
    }
    entry_t *h = &e->head;
    memcpy(h, sector + at, sizeof(*h));
    e->at = at;
    e->next = at + entry_size(h->key_size, h->size);
    e->key = sector + at + sizeof(*h);
    return h->key_size && h->key_size <= SF_NVS_KEY_MAX && h->size <= SF_NVS_VALUE_MAX &&
           (h->kind == VALUE || h->kind == TOMBSTONE) && e->next <= s->end;
}

static uint32_t checksum(const entry_t *head, const uint8_t *key)
{
    return sf_crc32(sf_crc32(0, head, 4), key, (size_t)head->key_size + head->size);
}

static bool has_key(const found_t *e, const void *key, size_t length)
{
    return e->head.key_size == length && !memcmp(e->key, key, length);
}

/* Find the first valid entry for a key at or after an entry boundary. */
static bool next(sf_nvs_handle_t s, uint32_t from, const void *key, size_t length, found_t *e)
{
    for (uint32_t at = from; decode(s, at, e); at = e->next) {
        if (has_key(e, key, length) && checksum(&e->head, e->key) == e->head.crc) {
            return true;
        }
    }
    return false;
}

/* Find the last valid entry for a key. */
static bool find(sf_nvs_handle_t s, const char *key, found_t *last)
{
    found_t e;
    bool found = false;
    for (uint32_t at = sizeof(header_t); next(s, at, key, strlen(key), &e); at = e.next) {
        *last = e;
        found = true;
    }
    return found;
}

/* Find the first live entry at or after an offset. */
static bool live(sf_nvs_handle_t s, uint32_t from, found_t *e)
{
    found_t later;
    for (uint32_t at = from; decode(s, at, e); at = e->next) {
        if (e->head.kind == VALUE && checksum(&e->head, e->key) == e->head.crc &&
            !next(s, e->next, e->key, e->head.key_size, &later)) {
            return true;
        }
    }
    return false;
}

/* Build an entry in the copy. An interruption while it is written to the NOR
 * leaves a wrong CRC, or a damaged head that mount() detects in the tail. */
static void append(uint32_t at, const char *key, const void *value, size_t size, uint8_t kind)
{
    entry_t head = {.size = (uint16_t)size, .key_size = (uint8_t)strlen(key), .kind = kind};
    uint8_t *const out = sector + at + sizeof(head);
    memset(sector + at, 0xff, entry_size(head.key_size, size));
    memcpy(out, key, head.key_size);
    if (size) {
        memcpy(out + head.key_size, value, size);
    }
    head.crc = checksum(&head, out);
    memcpy(sector + at, &head, sizeof(head));
}

/* Collect the live set and the change in another sector, then publish it. */
static sf_err_t move(sf_nvs_handle_t s, const char *key, const void *value, size_t size,
                     uint8_t kind)
{
    const uint32_t added = kind == VALUE ? entry_size(strlen(key), size) : 0;
    uint32_t end = sizeof(header_t);
    found_t e;
    /* Pack the copy in place. Only later entries decide whether one is live. */
    for (uint32_t at = end; live(s, at, &e); at = e.next) {
        if (!has_key(&e, key, strlen(key))) {
            memmove(sector + end, sector + e.at, e.next - e.at);
            end += e.next - e.at;
        }
    }
    if (end + added > END) {
        return SF_ERR_NO_MEM;
    }
    if (added) {
        append(end, key, value, size, kind);
        end += added;
    }
    header_t h = {MAGIC, s->sequence + 1, FORMAT, 0};
    h.crc = sf_crc32(0, &h, offsetof(header_t, crc));
    sf_err_t err = SF_ERR_IO;
    for (uint32_t n = 1; n < s->sectors; ++n) {
        const uint32_t target = (s->base + n * END) % (s->sectors * END);
        err = sf_flash_erase(s->flash, target, END);
        if (err == SF_OK) {
            err = sf_flash_write(s->flash, target + sizeof(h), sector + sizeof(h), end - sizeof(h));
        }
        if (err == SF_OK) {
            err = sf_flash_write(s->flash, target, &h, sizeof(h));
        }
        if (err == SF_OK) {
            s->base = target;
            s->sequence++;
            s->end = end;
            return SF_OK;
        }
    }
    return err;
}

static sf_err_t change(sf_nvs_handle_t s, const char *key, const void *value, size_t size,
                       uint8_t kind)
{
    const uint32_t need = entry_size(strlen(key), size);
    if (s->sequence && s->end + need <= END) {
        append(s->end, key, value, size, kind);
        if (sf_flash_write(s->flash, s->base + s->end, sector + s->end, need) == SF_OK) {
            s->end += need;
            return SF_OK;
        }
        /* Leave a damaged tail behind. An interrupted write can cause one. */
    }
    return move(s, key, value, size, kind);
}

static sf_err_t mount(sf_nvs_handle_t s)
{
    s->sequence = 0;
    s->base = 0;
    for (uint32_t base = 0; base < s->sectors * END; base += END) {
        header_t h;
        sf_err_t err = sf_flash_read(s->flash, base, &h, sizeof(h));
        if (err != SF_OK) {
            return err;
        }
        if (h.magic == MAGIC && h.format == FORMAT && h.sequence > s->sequence &&
            h.crc == sf_crc32(0, &h, offsetof(header_t, crc))) {
            s->sequence = h.sequence;
            s->base = base;
        }
    }
    s->end = END;
    sf_err_t err = sf_flash_read(s->flash, s->base, sector, END);
    uint32_t end = sizeof(header_t);
    found_t e;
    while (err == SF_OK && s->sequence && decode(s, end, &e)) {
        end = e.next;
    }
    s->end = end;
    return err;
}

static bool usable_key(const char *key)
{
    return key && *key && memchr(key, 0, SF_NVS_KEY_MAX + 1);
}

/* Take the store and read its entries. */
static sf_err_t begin(sf_nvs_handle_t s)
{
    if (s != &instance) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_driver_port_lock(&s->port, SF_DRIVER_MAX_WAIT_MS);
    if (err == SF_OK) {
        err = sf_flash_read(s->flash, s->base, sector, s->end);
        if (err != SF_OK) {
            sf_driver_port_unlock(&s->port);
        }
    }
    return err;
}

sf_err_t sf_nvs_open(const char *partition, sf_nvs_handle_t *out)
{
    sf_nvs_handle_t s = &instance;
    sf_flash_handle_t flash;
    sf_flash_info_t info;
    if (!out) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_flash_open(partition, &flash);
    if (err != SF_OK) {
        return err;
    }
    if (!s->flash) {
        err = sf_flash_info(flash, &info);
        if (err != SF_OK) {
            return err;
        }
        if (!info.writable || info.size < 2 * END) {
            return SF_ERR_NOT_SUPPORTED;
        }
        *s = (struct sf_nvs){.flash = flash, .sectors = info.size / END};
        err = mount(s);
        if (err == SF_OK) {
            err = sf_driver_port_claim(&s->port, 0);
        }
        if (err != SF_OK) {
            s->flash = NULL;
            return err;
        }
    } else if (s->flash != flash) {
        return SF_ERR_BUSY;
    }
    *out = s;
    return SF_OK;
}

static sf_err_t fetch(const found_t *e, void *value, size_t capacity, size_t *size)
{
    if (size) {
        *size = e->head.size;
    }
    if (e->head.size > capacity) {
        return SF_ERR_NO_MEM;
    }
    if (e->head.size) {
        memcpy(value, e->key + e->head.key_size, e->head.size);
    }
    return SF_OK;
}

sf_err_t sf_nvs_get(sf_nvs_handle_t s, const char *key, void *value, size_t capacity, size_t *size)
{
    if (!usable_key(key) || (capacity && !value)) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = begin(s);
    if (err != SF_OK) {
        return err;
    }
    found_t e;
    err = find(s, key, &e) && e.head.kind == VALUE ? fetch(&e, value, capacity, size)
                                                   : SF_ERR_NOT_FOUND;
    sf_driver_port_unlock(&s->port);
    return err;
}

sf_err_t sf_nvs_set(sf_nvs_handle_t s, const char *key, const void *value, size_t size)
{
    if (!usable_key(key) || (size && !value) || size > SF_NVS_VALUE_MAX) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = begin(s);
    if (err != SF_OK) {
        return err;
    }
    found_t e;
    if (!find(s, key, &e) || e.head.kind != VALUE || e.head.size != size ||
        (size && memcmp(e.key + e.head.key_size, value, size))) {
        err = change(s, key, value, size, VALUE);
    }
    sf_driver_port_unlock(&s->port);
    return err;
}

sf_err_t sf_nvs_erase(sf_nvs_handle_t s, const char *key)
{
    if (!usable_key(key)) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = begin(s);
    if (err != SF_OK) {
        return err;
    }
    found_t e;
    err = find(s, key, &e) && e.head.kind == VALUE ? change(s, key, NULL, 0, TOMBSTONE)
                                                   : SF_ERR_NOT_FOUND;
    sf_driver_port_unlock(&s->port);
    return err;
}

sf_err_t sf_nvs_next(sf_nvs_handle_t s, uint32_t *cursor, char key[SF_NVS_KEY_MAX + 1], void *value,
                     size_t capacity, size_t *size)
{
    if (!cursor || !key || (capacity && !value)) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = begin(s);
    if (err != SF_OK) {
        return err;
    }
    found_t e;
    err = SF_ERR_NOT_FOUND;
    if (live(s, *cursor < sizeof(header_t) ? sizeof(header_t) : *cursor, &e)) {
        memcpy(key, e.key, e.head.key_size);
        key[e.head.key_size] = 0;
        *cursor = e.next;
        err = fetch(&e, value, capacity, size);
    }
    sf_driver_port_unlock(&s->port);
    return err;
}
