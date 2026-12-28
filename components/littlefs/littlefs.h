#ifndef SF_LITTLEFS_H
#define SF_LITTLEFS_H

#include "components/driver/error.h"
#include "lfs.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Size of the static buffer that each open file supplies in lfs_file_config. */
enum { SF_LITTLEFS_CACHE_SIZE = 256 };

/* Bind a ptab data partition of two or more sectors to littlefs. One task
 * completes the first open before others use the file system. Pass the result
 * to the native lfs_mount(), lfs_format() and lfs_unmount(). The port owns all
 * buffers and serializes calls from different tasks. The image has one file
 * system. Opening the same partition again returns the same value. */
sf_err_t sf_littlefs_open(const char *partition, const struct lfs_config **out);

#ifdef __cplusplus
}
#endif
#endif
