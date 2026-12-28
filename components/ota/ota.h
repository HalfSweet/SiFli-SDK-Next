#ifndef SF_OTA_H
#define SF_OTA_H

#include "components/driver/error.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Update of the application slot that is not running. BL2 starts the new image
 * once. Unless the application confirms it, the next reset returns to the
 * previous slot. One task owns an update. All calls are for task context. */
typedef struct sf_ota *sf_ota_handle_t;

typedef enum {
    SF_OTA_STABLE,      /* No update, or a confirmed one. */
    SF_OTA_PENDING,     /* Published. The next reset starts the other slot. */
    SF_OTA_TRIAL,       /* This image runs for the first time. Confirm or reset. */
    SF_OTA_ROLLED_BACK, /* The last update did not start or was not confirmed. */
} sf_ota_state_t;

typedef struct {
    sf_ota_state_t state;
    uint32_t running_slot; /* 0 or 1. */
    uint32_t capacity;     /* Largest acceptable app.bin. */
} sf_ota_info_t;

/* SF_ERR_NOT_SUPPORTED without an ota partition in the ptab. */
sf_err_t sf_ota_info(sf_ota_info_t *out);

/* size is the length of app.bin. Rejected while the running image is a trial,
 * because the other slot is its rollback target. Withdraws a pending update. */
sf_err_t sf_ota_begin(size_t size, sf_ota_handle_t *out);
/* Append the next bytes in any quantity. Erases one sector at a time. */
sf_err_t sf_ota_write(sf_ota_handle_t update, const void *data, size_t size);
/* Check the complete image in NOR, then select it for the next reset. Either
 * result closes the handle, an error keeps the previous selection. */
sf_err_t sf_ota_finish(sf_ota_handle_t update);
/* Discard the written data. Closes the handle even if it returns an error. */
sf_err_t sf_ota_abort(sf_ota_handle_t update);

/* Keep the running image. Without a trial this succeeds and writes nothing, so
 * an application can call it after every successful self-test. */
sf_err_t sf_ota_confirm(void);

#ifdef __cplusplus
}
#endif
#endif
