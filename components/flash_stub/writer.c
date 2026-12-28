#include "components/flash_stub/writer.h"

#include <string.h>

#include "components/flash_stub/frame.h"
#include "components/flash_stub/lzma.h"
#include "components/flash_stub/port.h"

enum {
    /* Decoding a step takes about 30 us and a page program 250 us. The NOR waits when its
     * end is noticed late, so look for it after every step. */
    STEP = 32,
    STEPS = 8, /* Of one poll. */
    BLOCK_32K = 32 * 1024,
    BLOCK_64K = 64 * 1024,
    /* Data sheets allow up to 2 s for a block and 3 ms for a page. */
    ERASE_LIMIT_MS = 4000,
    PROGRAM_LIMIT_MS = 20,
};
/* A whole NOR can take minutes. The host decides how long it waits. */
#define NO_LIMIT UINT32_MAX
_Static_assert(STUB_QUEUE >= STUB_DICT + STEP + LZMA_SYMBOL_OUT, "the dictionary must fit");

/* A position inside the extents. */
typedef struct {
    uint32_t done, index, offset;
} cursor_t;

static struct {
    extent_t extents[STUB_EXTENT_MAX];
    uint32_t size; /* Of all extents. */
    uint32_t received, end;
    cursor_t erase, program;
    uint32_t pending; /* Bytes that become erased when the NOR is ready. */
    uint32_t started, allowed;
    bool busy, erase_only, whole, open;
    bool prepared; /* The page at the program cursor is in page. */
    uint8_t state, code, codec;
} job = {.state = STUB_DONE};

static uint8_t fifo[STUB_FIFO];
static uint8_t queue[STUB_QUEUE];
static uint32_t page[STUB_PAGE / 4];
static lzma_t lzma;

static void fail(uint8_t code)
{
    job.state = STUB_FAILED;
    job.code = code;
}

void writer_start(const extent_t *extents, unsigned count, uint8_t type)
{
    memset(&job, 0, sizeof(job));
    for (unsigned i = 0; i < count; ++i) {
        job.extents[i] = extents[i];
        job.size += extents[i].size;
    }
    job.erase_only = type != STUB_WRITE;
    job.whole = type == STUB_ERASE_CHIP;
    job.state = STUB_RUNNING;
    lzma.in = fifo;
    lzma.in_mask = STUB_FIFO - 1;
    lzma.out = queue;
    lzma.out_mask = STUB_QUEUE - 1;
    lzma.dict = STUB_DICT;
    lzma.size = job.size;
    lzma.in_pos = lzma.out_pos = 0;
}

bool writer_running(void)
{
    /* A failed job can leave the NOR busy. */
    return job.state == STUB_RUNNING || job.busy;
}

void writer_cancel(void)
{
    if (job.state == STUB_RUNNING) {
        fail(STUB_E_TIMEOUT);
    }
}

progress_t writer_progress(void)
{
    return (progress_t){
        .received = job.received,
        .limit = job.erase_only ? 0 : lzma.in_pos + STUB_FIFO,
        .done = job.erase_only ? job.erase.done : job.program.done,
        .state = job.state,
        .code = job.code,
    };
}

bool writer_feed(uint32_t offset, const uint8_t *data, uint32_t size)
{
    if (offset > job.received) {
        return false;
    }
    /* A repeated frame can still bring something new at its end. */
    const uint32_t known = job.received - offset;
    if (job.erase_only || job.state != STUB_RUNNING || known >= size) {
        return true;
    }
    data += known;
    size -= known;
    if (size > lzma.in_pos + STUB_FIFO - job.received) {
        fail(STUB_E_STREAM); /* The host ignored the limit. */
        return true;
    }
    const uint32_t at = job.received & (STUB_FIFO - 1);
    const uint32_t first = size < STUB_FIFO - at ? size : STUB_FIFO - at;
    memcpy(fifo + at, data, first);
    memcpy(fifo, data + first, size - first);
    job.received += size;
    return true;
}

static uint32_t address_of(const cursor_t *at)
{
    return job.extents[at->index].address + at->offset;
}

static void advance(cursor_t *at, uint32_t size)
{
    at->done += size;
    at->offset += size;
    if (at->offset == job.extents[at->index].size) {
        at->offset = 0;
        ++at->index;
    }
}

static bool blank(const uint32_t *words, uint32_t size)
{
    for (uint32_t i = 0; i < size / 4; ++i) {
        if (words[i] != UINT32_MAX) {
            return false;
        }
    }
    return true;
}

static void begin(uint32_t allowed_ms)
{
    job.busy = true;
    job.started = port_ms();
    job.allowed = allowed_ms;
}

static void erase_next(void)
{
    if (job.whole) {
        nor_erase_chip();
        job.pending = job.size;
        begin(NO_LIMIT);
        return;
    }
    const uint32_t address = address_of(&job.erase);
    const uint32_t left = job.extents[job.erase.index].size - job.erase.offset;
    uint32_t size = STUB_SECTOR;
    if (!(address % BLOCK_64K) && left >= BLOCK_64K) {
        size = BLOCK_64K;
    } else if (!(address % BLOCK_32K) && left >= BLOCK_32K) {
        size = BLOCK_32K;
    }
    if (blank(nor_view(address), size)) {
        advance(&job.erase, size);
        return;
    }
    nor_erase(address, size);
    job.pending = size;
    begin(ERASE_LIMIT_MS);
}

/* Make the next page while the NOR is busy with the one before. */
static bool prepare_page(void)
{
    if (!job.prepared && lzma.out_pos - job.program.done >= STUB_PAGE) {
        memcpy(page, queue + (job.program.done & (STUB_QUEUE - 1)), STUB_PAGE);
        if (job.codec == STUB_LZMA_THUMB) {
            stub_thumb_decode(address_of(&job.program), (uint8_t *)page);
        }
        job.prepared = true;
    }
    return job.prepared;
}

static void program_next(void)
{
    if (!blank(page, STUB_PAGE)) {
        nor_program(address_of(&job.program), page);
        begin(PROGRAM_LIMIT_MS);
    }
    advance(&job.program, STUB_PAGE);
    job.prepared = false;
}

static void drive_nor(void)
{
    if (job.busy) {
        if (nor_busy()) {
            if (port_ms() - job.started > job.allowed && job.state == STUB_RUNNING) {
                fail(STUB_E_TIMEOUT);
            }
            return;
        }
        job.busy = false;
        if (job.pending) {
            advance(&job.erase, job.pending);
            job.pending = 0;
        }
    }
    if (job.state != STUB_RUNNING) {
        return;
    }
    /* Program whatever is ready. Erase ahead while there is nothing to program. */
    if (job.erase.done > job.program.done && prepare_page()) {
        program_next();
    } else if (job.erase.done < job.size) {
        erase_next();
    } else if (job.erase_only || job.program.done == job.size) {
        job.state = STUB_DONE;
    }
}

static bool open_stream(void)
{
    if (job.received < STUB_STREAM_HEADER) {
        return false;
    }
    const uint32_t length = load_u32(fifo + 4);
    job.codec = fifo[0];
    lzma.in_pos = STUB_STREAM_HEADER;
    job.end = STUB_STREAM_HEADER + length;
    job.open = true;
    if (job.codec == STUB_RAW ? length != job.size
                              : job.codec > STUB_LZMA_THUMB || !lzma_init(&lzma, fifo[1])) {
        fail(STUB_E_STREAM);
        return false;
    }
    return true;
}

static void decode(void)
{
    if (!job.open && !open_stream()) {
        return;
    }
    const uint32_t queued = lzma.out_pos - job.program.done;
    if (lzma.out_pos == job.size || queued > STUB_QUEUE - STEP - LZMA_SYMBOL_OUT) {
        return;
    }
    if (job.received > job.end) {
        fail(STUB_E_STREAM);
        return;
    }
    if (job.codec == STUB_RAW) {
        uint32_t size = job.received - lzma.in_pos;
        size = size < STEP ? size : STEP;
        while (size--) {
            queue[lzma.out_pos++ & (STUB_QUEUE - 1)] = fifo[lzma.in_pos++ & (STUB_FIFO - 1)];
        }
        return;
    }
    if (lzma_decode(&lzma, job.received, job.received == job.end, lzma.out_pos + STEP) ==
        LZMA_CORRUPT) {
        fail(STUB_E_STREAM);
    }
}

void writer_poll(void)
{
    for (unsigned i = 0; i < STEPS; ++i) {
        drive_nor();
        if (job.state != STUB_RUNNING || job.erase_only) {
            return;
        }
        (void)prepare_page();
        decode();
    }
}

void stub_thumb_decode(uint32_t address, uint8_t page[STUB_PAGE])
{
    for (uint32_t i = 0; i + 4 <= STUB_PAGE; i += 2) {
        if ((page[i + 1] & 0xf8) != 0xf0 || (page[i + 3] & 0xf8) != 0xf8) {
            continue;
        }
        const uint32_t target = (uint32_t)(page[i + 1] & 7) << 19 | (uint32_t)page[i] << 11 |
                                (uint32_t)(page[i + 3] & 7) << 8 | page[i + 2];
        const uint32_t offset = target - ((address + i + 4) >> 1);
        page[i + 1] = 0xf0 | (offset >> 19 & 7);
        page[i] = (uint8_t)(offset >> 11);
        page[i + 3] = 0xf8 | (offset >> 8 & 7);
        page[i + 2] = (uint8_t)offset;
        i += 2;
    }
}
