#ifndef SF_NVS_H
#define SF_NVS_H

#include "components/driver/error.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Small settings that survive power loss at any instruction. One NOR sector
 * holds the live set. When it fills up the store moves to the next sector of
 * the partition, so every additional sector extends its lifetime. The store
 * searches a copy of the sector in 4 KiB of static RAM. */
enum {
    SF_NVS_KEY_MAX = 31, /* Characters, without the terminating NUL. */
    SF_NVS_VALUE_MAX = 1024,
    SF_NVS_CAPACITY = 4080, /* All entries: 8 bytes, key and value, rounded up to 4. */
};

typedef struct sf_nvs *sf_nvs_handle_t;

/* Task context only. One task completes the first open before others use the
 * store. The image has one store, in a ptab data partition of two or more
 * sectors. Opening the same partition again returns the same handle. A blank or
 * foreign partition starts empty. */
sf_err_t sf_nvs_open(const char *partition, sf_nvs_handle_t *out);

/* size receives the stored length, also with SF_ERR_NO_MEM when it exceeds
 * capacity. A missing key returns SF_ERR_NOT_FOUND. */
sf_err_t sf_nvs_get(sf_nvs_handle_t store, const char *key, void *value, size_t capacity,
                    size_t *size);
/* After SF_OK the new value is durable. After power loss or an error the key
 * has either its previous or its new value. Equal values are not rewritten. A
 * change that does not fit in the sector includes the move to the next one. */
sf_err_t sf_nvs_set(sf_nvs_handle_t store, const char *key, const void *value, size_t size);
sf_err_t sf_nvs_erase(sf_nvs_handle_t store, const char *key);

/* Visit all keys. Start with a zero cursor and stop at SF_ERR_NOT_FOUND. A
 * change to the store in between can repeat or omit keys. SF_ERR_NO_MEM still
 * supplies the key and size and advances the cursor. */
sf_err_t sf_nvs_next(sf_nvs_handle_t store, uint32_t *cursor, char key[SF_NVS_KEY_MAX + 1],
                     void *value, size_t capacity, size_t *size);

#ifdef __cplusplus
}
#endif
#endif
