#ifndef SF_DRIVER_ERROR_H
#define SF_DRIVER_ERROR_H

/* Shared by driver components and their OS-independent controller adapters. */
typedef enum {
    SF_OK = 0,
    SF_ERR_INVALID_ARG,
    SF_ERR_INVALID_STATE,
    SF_ERR_BUSY,
    SF_ERR_TIMEOUT,
    SF_ERR_IO,
    SF_ERR_NACK,
    SF_ERR_NO_MEM,
    SF_ERR_NOT_SUPPORTED,
    SF_ERR_NOT_FOUND,
} sf_err_t;

/* Lock wait in milliseconds. Zero requests an immediate attempt. */
#define SF_DRIVER_MAX_WAIT_MS 60000u

#endif
