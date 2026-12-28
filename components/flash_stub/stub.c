#include "components/flash_stub/stub.h"

#include <string.h>

#include "components/flash_stub/frame.h"
#include "components/flash_stub/port.h"
#include "components/flash_stub/writer.h"

enum {
    /* A raised rate has to prove itself with a valid frame. Afterwards a silent host is
     * gone, and the next one expects the start rate. */
    PROVE_MS = 150,
    SILENT_MS = 3000,

    REPORT_STREAM = 4096,
    REPORT_DONE = 16 * 1024,
    REPORT_MS = 200, /* Of an erase of the whole NOR, which has nothing else to report. */
    DIGESTS_PER_FRAME = 32,
};

static frame_rx_t rx;
static uint8_t wire[2][FRAME_WIRE];
static unsigned filling;   /* The wire buffer that is not being sent. */
static uint32_t filled;    /* Its size once the frame is complete. */
static uint32_t next_baud; /* Switch after the pending reply. */
static bool reset_next;    /* Reset after the pending reply. */
static bool raised, proven;
static uint32_t heard;

/* A READ or DIGEST_OF in progress. */
static struct {
    uint8_t type, tag;
    uint32_t address, left;
} query;

/* The last ERASE or WRITE. */
static struct {
    bool known, report, gap, whole;
    uint8_t tag;
    uint32_t reported;
    progress_t sent;
} job;

/* Send the completed buffer as soon as the line is free. */
static void flush(void)
{
    if (!filled || port_sending()) {
        return;
    }
    port_send(wire[filling], filled);
    filling ^= 1;
    filled = 0;
    if (reset_next) {
        port_reset();
    }
    if (next_baud) {
        port_set_baud(next_baud);
        raised = next_baud != STUB_START_BAUD;
        proven = false;
        heard = port_ms();
        next_baud = 0;
    }
}

static frame_tx_t reply(uint8_t type, uint8_t tag)
{
    while (filled) {
        flush();
    }
    frame_tx_t tx;
    frame_begin(&tx, wire[filling], type, tag);
    return tx;
}

static void complete(frame_tx_t *tx)
{
    filled = frame_end(tx);
    flush();
}

static void refuse(uint8_t tag, uint8_t code)
{
    frame_tx_t tx = reply(STUB_ERROR, tag);
    frame_put(&tx, &code, 1);
    complete(&tx);
}

static void accept(uint8_t tag)
{
    frame_tx_t tx = reply(STUB_OK, tag);
    complete(&tx);
}

/* All ranges of a request lie in the NOR of the first one. */
static uint8_t check(uint32_t address, uint32_t size, uint32_t alignment, const nor_info_t **open)
{
    if (!*open) {
        const uint8_t error = nor_open(address, open);
        if (error) {
            return error;
        }
    }
    const nor_info_t *nor = *open;
    const uint32_t offset = address - nor->base;
    return !size || (address | size) % alignment || offset >= nor->size || size > nor->size - offset
               ? STUB_E_RANGE
               : STUB_E_NONE;
}

static uint8_t start_query(uint8_t type, uint8_t tag, const uint8_t *in, uint32_t size)
{
    if (size != 8) {
        return STUB_E_REQUEST;
    }
    const uint32_t address = load_u32(in), length = load_u32(in + 4);
    const nor_info_t *nor = NULL;
    const uint8_t error = check(address, length, type == STUB_READ ? 1 : STUB_SECTOR, &nor);
    if (!error) {
        query.type = type;
        query.tag = tag;
        query.address = address;
        query.left = length;
    }
    return error;
}

static void accept_job(const extent_t *extents, unsigned count, uint8_t type, uint8_t tag)
{
    writer_start(extents, count, type);
    job.known = job.report = true;
    job.whole = type == STUB_ERASE_CHIP;
    job.tag = tag;
    job.sent = (progress_t){0};
}

static uint8_t start_job(uint8_t type, uint8_t tag, const uint8_t *in, uint32_t size)
{
    static extent_t extents[STUB_EXTENT_MAX];
    const uint32_t count = size / 8;
    if (!count || size % 8 || count > STUB_EXTENT_MAX) {
        return STUB_E_REQUEST;
    }
    const nor_info_t *nor = NULL;
    for (uint32_t i = 0; i < count; ++i) {
        extents[i] = (extent_t){load_u32(in + 8 * i), load_u32(in + 8 * i + 4)};
        const uint8_t error = check(extents[i].address, extents[i].size, STUB_SECTOR, &nor);
        if (error) {
            return error;
        }
    }
    accept_job(extents, count, type, tag);
    return STUB_E_NONE;
}

static uint8_t start_chip_erase(uint8_t tag, const uint8_t *in, uint32_t size)
{
    const nor_info_t *nor;
    const uint8_t error = size == 4 ? nor_open(load_u32(in), &nor) : STUB_E_REQUEST;
    if (!error) {
        accept_job(&(extent_t){nor->base, nor->size}, 1, STUB_ERASE_CHIP, tag);
    }
    return error;
}

static void receive_data(uint8_t tag, const uint8_t *in, uint32_t size)
{
    if (!job.known || tag != job.tag || size < 4) {
        return;
    }
    const bool gap = !writer_feed(load_u32(in), in + 4, size - 4);
    /* Report a gap once. The host answers it from the missing byte on. */
    if ((gap && !job.gap) || size == 4) {
        job.report = true;
    }
    job.gap = gap;
}

static void handle(const uint8_t *body, uint32_t length)
{
    const uint8_t type = body[0], tag = body[1];
    const uint8_t *in = body + 2;
    const uint32_t size = length - 2;
    uint8_t error = STUB_E_NONE;

    if (type == STUB_DATA) {
        receive_data(tag, in, size);
        return;
    }
    if ((type == STUB_ERASE || type == STUB_WRITE || type == STUB_ERASE_CHIP) && job.known &&
        tag == job.tag) {
        job.report = true; /* Only the reply was lost. */
        return;
    }
    if (writer_running() && type != STUB_HELLO) {
        refuse(tag, STUB_E_BUSY);
        return;
    }
    if (!writer_running()) {
        /* Tags repeat after 256 requests, so forget the job once the host has moved on. */
        job.known = false;
        query.left = 0;
    }
    switch (type) {
    case STUB_HELLO: {
        frame_tx_t tx = reply(STUB_INFO, tag);
        const uint32_t info[] = {STUB_VERSION,    port_chip(), STUB_DATA_MAX,
                                 STUB_EXTENT_MAX, STUB_FIFO,   STUB_DICT};
        for (unsigned i = 0; i < sizeof(info) / sizeof(info[0]); ++i) {
            frame_put_u32(&tx, info[i]);
        }
        complete(&tx);
        return;
    }
    case STUB_BAUD: {
        const uint32_t rate = size == 4 ? load_u32(in) : 0;
        if (!port_can_baud(rate)) {
            error = STUB_E_BAUD;
            break;
        }
        next_baud = rate;
        accept(tag);
        return;
    }
    case STUB_PROBE: {
        const nor_info_t *nor;
        error = size == 4 ? nor_open(load_u32(in), &nor) : STUB_E_REQUEST;
        if (error) {
            break;
        }
        frame_tx_t tx = reply(STUB_NOR, tag);
        frame_put_u32(&tx, nor->base);
        frame_put_u32(&tx, nor->size);
        frame_put_u32(&tx, nor->jedec);
        complete(&tx);
        return;
    }
    case STUB_DIGEST_OF:
    case STUB_READ:
        error = start_query(type, tag, in, size);
        break;
    case STUB_ERASE:
    case STUB_WRITE:
        error = start_job(type, tag, in, size);
        break;
    case STUB_ERASE_CHIP:
        error = start_chip_erase(tag, in, size);
        break;
    case STUB_RESET:
        reset_next = true;
        accept(tag);
        return;
    default:
        error = STUB_E_REQUEST;
        break;
    }
    if (error) {
        refuse(tag, error);
    }
}

static void answer_query(void)
{
    frame_tx_t tx;
    if (query.type == STUB_DIGEST_OF) {
        tx = reply(STUB_DIGESTS, query.tag);
        frame_put_u32(&tx, query.address);
        for (unsigned i = 0; i < DIGESTS_PER_FRAME && query.left; ++i) {
            uint8_t digest[STUB_DIGEST];
            if (!nor_digest(query.address, digest)) {
                query.left = 0;
                refuse(query.tag, STUB_E_TIMEOUT);
                return;
            }
            frame_put(&tx, digest, sizeof(digest));
            query.address += STUB_SECTOR;
            query.left -= STUB_SECTOR;
        }
    } else {
        /* Whole blank sectors take no time on the line. */
        static uint32_t chunk[STUB_DATA_MAX / 4 + 1];
        const uint32_t start = query.address;
        uint32_t skipped = 0;
        while (!(query.address % STUB_SECTOR) && query.left >= STUB_SECTOR &&
               skipped < 16 * STUB_SECTOR) {
            const uint32_t *words = nor_view(query.address);
            unsigned i = 0;
            while (i < STUB_SECTOR / 4 && words[i] == UINT32_MAX) {
                ++i;
            }
            if (i < STUB_SECTOR / 4) {
                break;
            }
            query.address += STUB_SECTOR;
            query.left -= STUB_SECTOR;
            skipped += STUB_SECTOR;
        }
        if (skipped) {
            tx = reply(STUB_BLANK, query.tag);
            frame_put_u32(&tx, start);
            frame_put_u32(&tx, skipped);
        } else {
            uint32_t size = STUB_DATA_MAX - start % STUB_DATA_MAX;
            size = size < query.left ? size : query.left;
            /* Read the mapped NOR by words. */
            const uint32_t *words = nor_view(start & ~3u);
            const uint32_t skew = start % 4;
            for (uint32_t i = 0; i < (skew + size + 3) / 4; ++i) {
                chunk[i] = words[i];
            }
            tx = reply(STUB_CONTENT, query.tag);
            frame_put_u32(&tx, start);
            frame_put(&tx, (const uint8_t *)chunk + skew, size);
            query.address += size;
            query.left -= size;
        }
    }
    complete(&tx);
}

static void report_job(void)
{
    const progress_t now = writer_progress();
    const bool due =
        job.whole && now.state == STUB_RUNNING && port_ms() - job.reported >= REPORT_MS;
    if (!job.report && !due && now.state == job.sent.state &&
        now.limit - job.sent.limit < REPORT_STREAM && now.done - job.sent.done < REPORT_DONE) {
        return;
    }
    frame_tx_t tx = reply(STUB_PROGRESS, job.tag);
    frame_put_u32(&tx, now.received);
    frame_put_u32(&tx, now.limit);
    frame_put_u32(&tx, now.done);
    const uint8_t state = now.state == STUB_RUNNING && job.gap ? STUB_GAP : now.state;
    frame_put(&tx, &state, 1);
    frame_put(&tx, &now.code, 1);
    complete(&tx);
    job.report = false;
    job.reported = port_ms();
    job.sent = now;
}

static void receive(void)
{
    const uint8_t *data;
    size_t size = port_receive(&data);
    while (size) {
        size_t used;
        const bool whole = frame_receive(&rx, data, size, &used);
        port_consume(used);
        if (whole) {
            heard = port_ms();
            proven = true;
            handle(rx.body, rx.length);
        }
        data += used;
        size -= used;
    }
}

/* A host that is gone leaves neither a raised rate nor a waiting job to the next one. */
static void watch_host(void)
{
    /* The host is silent while it gets an answer and while the NOR works off the last data. */
    static uint32_t worked;
    const uint32_t done = writer_progress().done;
    if (query.left || (writer_running() && (job.whole || done != worked))) {
        heard = port_ms();
    }
    worked = done;
    if (port_ms() - heard <= (raised && !proven ? PROVE_MS : SILENT_MS)) {
        return;
    }
    writer_cancel();
    if (raised) {
        next_baud = 0;
        raised = false;
        port_set_baud(STUB_START_BAUD);
    }
}

void stub_init(void)
{
    memset(&rx, 0, sizeof(rx));
    memset(&query, 0, sizeof(query));
    memset(&job, 0, sizeof(job));
    filling = filled = next_baud = 0;
    reset_next = raised = proven = false;
    heard = port_ms();
    port_set_baud(STUB_START_BAUD);
}

void stub_poll(void)
{
    receive();
    flush();
    watch_host();
    writer_poll();
    if (filled) {
        return;
    }
    if (job.known) {
        report_job();
    }
    if (!filled && query.left) {
        answer_query();
    }
}
