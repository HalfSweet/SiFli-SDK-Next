#ifndef SF_FLASH_STUB_WRITER_H
#define SF_FLASH_STUB_WRITER_H

#include <stdbool.h>
#include <stdint.h>

#include "components/flash_stub/protocol.h"

/* One erase or write job. The host fills the FIFO while the decoder fills the queue and
 * the NOR erases and programs, so the slowest of the three sets the pace. */

typedef struct {
    uint32_t address, size;
} extent_t;

typedef struct {
    uint32_t received; /* Bytes of the stream so far, without a gap. */
    uint32_t limit;    /* The stream may continue up to here. */
    uint32_t done;     /* Bytes of the extents that are finished. */
    uint8_t state, code;
} progress_t;

/* The extents are sector-aligned and lie inside the open NOR. type is STUB_WRITE, STUB_ERASE
 * or STUB_ERASE_CHIP, which takes the whole NOR as its only extent. */
void writer_start(const extent_t *extents, unsigned count, uint8_t type);
bool writer_running(void);
/* Give up a running job. */
void writer_cancel(void);
/* Store what continues the stream at offset. Returns false if a part before it is missing. */
bool writer_feed(uint32_t offset, const uint8_t *data, uint32_t size);
/* Do a small piece of work. */
void writer_poll(void);
progress_t writer_progress(void);

/* Undo the Thumb BL conversion of one page. */
void stub_thumb_decode(uint32_t address, uint8_t page[STUB_PAGE]);

#endif
