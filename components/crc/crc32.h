#ifndef SF_CRC32_H
#define SF_CRC32_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Software CRC-32/ISO-HDLC for any context, equal to zlib.crc32(data, crc).
 * Start with zero and pass the previous result to continue a stream. */
uint32_t sf_crc32(uint32_t crc, const void *data, size_t size);

#ifdef __cplusplus
}
#endif
#endif
