/* A host and a NOR around the real stub. The line can lose and damage frames. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "components/crc/crc32.h"
#include "components/flash_stub/frame.h"
#include "components/flash_stub/lzma.h"
#include "components/flash_stub/port.h"
#include "components/flash_stub/stub.h"
#include "components/flash_stub/testdata.h"
#include "components/flash_stub/writer.h"

enum { BASE = 0x12000000, NOR_SIZE = 2 * 1024 * 1024 };

/* The fake chip. */
static uint32_t nor[NOR_SIZE / 4];
static unsigned busy_polls, page_polls = 3, erases, chip_erases, programs;
static bool stuck;
static bool restarted; /* The NOR erases since before the chip restarted. */
static uint32_t now, baud, resets;
static uint8_t to_stub[256 * 1024];
static size_t to_stub_size, to_stub_read;
static frame_rx_t host_rx;
static uint8_t replies[1024][FRAME_BODY];
static uint32_t reply_size[1024];
static unsigned reply_in, reply_out;

uint32_t port_ms(void)
{
    return now;
}

uint32_t port_chip(void)
{
    return 0xc2051c01;
}

void port_reset(void)
{
    ++resets;
    /* The stub sends nothing after this, so the test can go on. */
    extern _Noreturn void leave_reset(void);
    leave_reset();
}

size_t port_receive(const uint8_t **data)
{
    *data = to_stub + to_stub_read;
    const size_t left = to_stub_size - to_stub_read;
    return left < 700 ? left : 700;
}

void port_consume(size_t size)
{
    to_stub_read += size;
}

bool port_sending(void)
{
    return false;
}

void port_send(const uint8_t *data, size_t size)
{
    while (size) {
        size_t used;
        if (frame_receive(&host_rx, data, size, &used)) {
            assert(reply_in - reply_out < 1024);
            memcpy(replies[reply_in % 1024], host_rx.body, host_rx.length);
            reply_size[reply_in++ % 1024] = host_rx.length;
        }
        data += used;
        size -= used;
    }
}

bool port_can_baud(uint32_t rate)
{
    return rate >= 9600 && rate <= 6000000;
}

void port_set_baud(uint32_t rate)
{
    baud = rate;
}

uint8_t nor_open(uint32_t address, const nor_info_t **info)
{
    static const nor_info_t found = {BASE, NOR_SIZE, 0x1540ef};
    *info = &found;
    return address - BASE >= 0x2000000 ? STUB_E_NO_NOR : restarted ? STUB_E_BUSY : STUB_E_NONE;
}

bool nor_busy(void)
{
    if (stuck) {
        return true;
    }
    if (busy_polls) {
        --busy_polls;
    }
    return busy_polls != 0;
}

void nor_erase(uint32_t address, uint32_t size)
{
    assert(!busy_polls && !(address % size) && address - BASE + size <= NOR_SIZE);
    memset((uint8_t *)nor + (address - BASE), 0xff, size);
    busy_polls = 40;
    ++erases;
}

void nor_erase_chip(void)
{
    assert(!busy_polls);
    memset(nor, 0xff, sizeof(nor));
    stuck = true; /* Until the test ends it. */
    ++chip_erases;
}

void nor_program(uint32_t address, const uint32_t page[STUB_PAGE / 4])
{
    assert(!busy_polls && !(address % STUB_PAGE));
    for (unsigned i = 0; i < STUB_PAGE / 4; ++i) {
        nor[(address - BASE) / 4 + i] &= page[i];
    }
    busy_polls = page_polls;
    ++programs;
}

const uint32_t *nor_view(uint32_t address)
{
    assert(!busy_polls);
    return nor + (address - BASE) / 4;
}

bool nor_digest(uint32_t sector, uint8_t out[STUB_DIGEST])
{
    memset(out, 0, STUB_DIGEST);
    const uint32_t crc = sf_crc32(0, nor_view(sector), STUB_SECTOR);
    memcpy(out, &crc, 4);
    return true;
}

/* The host. */
static unsigned lose_every, sent_frames;

static void put_u32(uint8_t *out, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) {
        out[i] = (uint8_t)(value >> 8 * i);
    }
}

static void send(uint8_t type, uint8_t tag, const void *payload, size_t size)
{
    static const uint8_t wake[] = {0x41, 0x54, 0x53, 0x46, 0x33, 0x32, 0x05, 0x21};
    uint8_t out[FRAME_WIRE];
    frame_tx_t tx;
    frame_begin(&tx, out, type, tag);
    frame_put(&tx, payload, size);
    uint32_t length = frame_end(&tx);
    assert(length <= sizeof(out));
    memmove(to_stub, to_stub + to_stub_read, to_stub_size - to_stub_read);
    to_stub_size -= to_stub_read;
    to_stub_read = 0;
    if (lose_every && ++sent_frames % lose_every == 0) {
        if (sent_frames % 2) {
            return;
        }
        out[length / 2] ^= 0x10;
    }
    assert(to_stub_size + length <= sizeof(to_stub));
    memcpy(to_stub + to_stub_size, out, length);
    to_stub_size += length;
    if (!lose_every) {
        for (size_t i = to_stub_read; i + 8 <= to_stub_size; ++i) {
            assert(memcmp(to_stub + i, wake, sizeof(wake)));
        }
    }
}

static void send_words(uint8_t type, uint8_t tag, const uint32_t *words, unsigned count)
{
    uint8_t bytes[8 * STUB_EXTENT_MAX];
    for (unsigned i = 0; i < count; ++i) {
        put_u32(bytes + 4 * i, words[i]);
    }
    send(type, tag, bytes, 4 * count);
}

/* The next reply, or NULL when the stub has nothing to say for a while. */
static const uint8_t *next(uint32_t *size)
{
    for (unsigned i = 0; reply_in == reply_out && i < 20000; ++i) {
        stub_poll();
    }
    if (reply_in == reply_out) {
        return NULL;
    }
    *size = reply_size[reply_out % 1024];
    return replies[reply_out++ % 1024];
}

static const uint8_t *expect(uint8_t type, uint8_t tag, uint32_t payload)
{
    uint32_t size;
    const uint8_t *body = next(&size);
    assert(body && body[0] == type && body[1] == tag && size == 2 + payload);
    return body + 2;
}

/* Returns the code of the finished job. */
static uint8_t write_stream(uint8_t tag, const uint32_t *extents, unsigned count,
                            const uint8_t *stream, uint32_t size)
{
    send_words(STUB_WRITE, tag, extents, 2 * count);
    uint32_t sent = 0, limit = 0, silent = 0, received = 0, resent = UINT32_MAX;
    for (;;) {
        while (sent < size && sent < limit) {
            uint8_t data[4 + STUB_DATA_MAX];
            uint32_t n = size - sent < STUB_DATA_MAX ? size - sent : STUB_DATA_MAX;
            n = n < limit - sent ? n : limit - sent;
            put_u32(data, sent);
            memcpy(data + 4, stream + sent, n);
            send(STUB_DATA, tag, data, 4 + n);
            sent += n;
        }
        uint32_t length;
        const uint8_t *body = next(&length);
        if (!body) {
            /* The timeout of a host: send what is not confirmed again. */
            assert(++silent < 1000);
            if (!limit) {
                send_words(STUB_WRITE, tag, extents, 2 * count);
            } else {
                uint8_t poll[4];
                sent = received;
                put_u32(poll, sent);
                send(STUB_DATA, tag, poll, 4);
            }
            continue;
        }
        if (body[1] != tag) {
            continue; /* A late answer to the request before. */
        }
        if (body[0] == STUB_ERROR) {
            /* The NOR still works on the job before, which failed. */
            assert(body[2] == STUB_E_BUSY);
            send_words(STUB_WRITE, tag, extents, 2 * count);
            continue;
        }
        assert(body[0] == STUB_PROGRESS && length == 16);
        received = load_u32(body + 2);
        limit = load_u32(body + 6);
        /* Reports that were on their way before the repetition show the same gap. */
        if (body[14] == STUB_GAP && received != resent) {
            sent = resent = received;
        }
        if (body[14] >= STUB_DONE) {
            return body[15];
        }
    }
}

static uint8_t image[1024 * 1024 + 256 * 1024];

/* The same generator as the one that made testdata.h. */
static void make_image(uint8_t *out, uint32_t size)
{
    uint32_t x = 0x12345678, n = 0;
    while (n < size) {
        uint8_t part[304];
        uint32_t length = 0;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        const uint32_t k = x & 7;
        if (k == 0 && n > 600) {
            const uint32_t distance = (x >> 8) % 512 + 1;
            for (uint32_t left = (x >> 20) % 300 + 2; left && n < size; --left, ++n) {
                out[n] = out[n - distance];
            }
        } else if (k < 4) {
            part[length++] = (uint8_t)(x >> 8);
        } else if (k == 4) {
            put_u32(part, 0xf000 | (x >> 9 & 0x7ff) | (0xf800 | (x >> 20 & 0x7ff)) << 16);
            length = 4;
        } else {
            for (; length < k - 3; ++length) {
                part[length] = x >> 8 & 15;
            }
        }
        for (uint32_t i = 0; i < length && n < size; ++i) {
            out[n++] = part[i];
        }
    }
}

static void put_header(uint8_t *stream, uint8_t codec, uint8_t props, uint32_t size)
{
    memset(stream, 0, STUB_STREAM_HEADER);
    stream[0] = codec;
    stream[1] = props;
    put_u32(stream + 4, size);
}

/* A failed job can leave the NOR busy. */
static void settle(void)
{
    while (writer_running()) {
        stub_poll();
    }
}

/* Until a job without data has erased all it can. */
static void settle_erases(void)
{
    for (unsigned i = 0; i < 20000; ++i) {
        stub_poll();
    }
}

static void start(void)
{
    settle();
    reply_out = reply_in;
    to_stub_read = to_stub_size = 0;
    busy_polls = 0;
    stub_init();
}

static void test_frames(void)
{
    static frame_rx_t rx;
    uint8_t body[FRAME_BODY], out[FRAME_WIRE];
    for (unsigned n = 0; n <= FRAME_BODY - 2; n += n < 520 ? 1 : 97) {
        for (unsigned pattern = 0; pattern < 4; ++pattern) {
            for (unsigned i = 0; i < n; ++i) {
                body[i] = pattern == 0 ? 0 : pattern == 1 ? 5 : pattern == 2 ? 0x77 : rand();
            }
            frame_tx_t tx;
            frame_begin(&tx, out, 9, 8);
            frame_put(&tx, body, n);
            const uint32_t size = frame_end(&tx);
            assert(size <= FRAME_WIRE && out[0] == 5 && out[size - 1] == 5);
            for (unsigned i = 1; i < size - 1; ++i) {
                assert(out[i] != 5);
            }
            size_t used = 0, at = 0;
            bool whole = false;
            while (at < size && !whole) {
                whole = frame_receive(&rx, out + at, at + 100 < size ? 100 : size - at, &used);
                at += used;
            }
            assert(whole && at == size && rx.length == n + 2 && !memcmp(rx.body + 2, body, n));
            /* Any damaged byte makes the frame disappear. */
            out[1 + rand() % (size - 2)] ^= 1 << rand() % 8;
            assert(!frame_receive(&rx, out, size, &used) && used == size);
        }
    }
    /* Noise longer than a frame does not hide the next one. */
    for (unsigned i = 0; i < 10000; ++i) {
        const uint8_t noise = 0x33;
        size_t used;
        assert(!frame_receive(&rx, &noise, 1, &used));
    }
    frame_tx_t tx;
    frame_begin(&tx, out, 1, 2);
    size_t used;
    assert(frame_receive(&rx, out, frame_end(&tx), &used) && rx.length == 2);
}

static void test_lzma(void)
{
    static uint8_t in[8192], out[16384], expected[12288];
    static lzma_t z;
    make_image(expected, sizeof(expected));
    /* Feed one byte at a time through rings that wrap, with the output larger than one. */
    z = (lzma_t){.in = in, .in_mask = 63, .out = out, .out_mask = 8191, .size = 12288};
    z.in_pos = 0xffffff00;
    z.dict = 4096;
    assert(lzma_init(&z, packed_props));
    uint32_t end = z.in_pos, checked = 0, fed = 0;
    while (z.out_pos < z.size) {
        const lzma_result_t result = lzma_decode(&z, end, fed == sizeof(packed), z.out_pos + 1);
        if (result == LZMA_STARVED) {
            assert(fed < sizeof(packed));
            in[end++ & 63] = packed[fed++];
        } else {
            assert(result == LZMA_OK);
        }
        for (; checked < z.out_pos; ++checked) {
            static uint8_t page[STUB_PAGE];
            page[checked % STUB_PAGE] = out[checked & 8191];
            if (checked % STUB_PAGE == STUB_PAGE - 1) {
                stub_thumb_decode(0x12010000 + checked + 1 - STUB_PAGE, page);
                assert(!memcmp(page, expected + checked + 1 - STUB_PAGE, STUB_PAGE));
            }
        }
    }
    assert(checked == 12288);
    /* Damaged streams end with an error or wrong data, never outside the rings. */
    for (unsigned round = 0; round < 2000; ++round) {
        memcpy(in, packed, sizeof(packed));
        for (unsigned i = 0; i < 1 + round % 4; ++i) {
            in[rand() % sizeof(packed)] ^= 1 << rand() % 8;
        }
        z.in_mask = 8191;
        z.in_pos = 0;
        assert(lzma_init(&z, packed_props));
        while (z.out_pos < z.size &&
               lzma_decode(&z, sizeof(packed), true, z.out_pos + 256) == LZMA_OK) {
        }
        assert(z.out_pos <= z.size);
    }
    assert(!lzma_init(&z, 225) && !lzma_init(&z, 4));
}

static void test_requests(void)
{
    start();
    assert(baud == STUB_START_BAUD);
    send(STUB_HELLO, 7, NULL, 0);
    const uint8_t *info = expect(STUB_INFO, 7, 24);
    assert(load_u32(info) == STUB_VERSION && load_u32(info + 4) == 0xc2051c01);
    send_words(STUB_PROBE, 8, (uint32_t[]){BASE + 4096}, 1);
    assert(load_u32(expect(STUB_NOR, 8, 12) + 4) == NOR_SIZE);
    send_words(STUB_PROBE, 9, (uint32_t[]){0x60000000}, 1);
    assert(*expect(STUB_ERROR, 9, 1) == STUB_E_NO_NOR);
    send(0x7f, 10, NULL, 0);
    assert(*expect(STUB_ERROR, 10, 1) == STUB_E_REQUEST);

    static const uint32_t bad[][2] = {
        {BASE, 0},
        {BASE + 1, 4096},
        {BASE, 4095},
        {BASE + NOR_SIZE, 4096},
        {BASE + NOR_SIZE - 4096, 8192},
        {BASE + 4096, 0xfffff000},
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        for (uint8_t type = STUB_ERASE; type <= STUB_WRITE; ++type) {
            send_words(type, 11, bad[i], 2);
            assert(*expect(STUB_ERROR, 11, 1) == STUB_E_RANGE);
        }
        send_words(STUB_DIGEST_OF, 11, bad[i], 2);
        assert(*expect(STUB_ERROR, 11, 1) == STUB_E_RANGE);
    }
    send(STUB_WRITE, 12, "1234567", 7);
    assert(*expect(STUB_ERROR, 12, 1) == STUB_E_REQUEST);
}

static void test_queries(void)
{
    start();
    memset(nor, 0xff, sizeof(nor));
    make_image((uint8_t *)nor + 40000, 9000);
    send_words(STUB_DIGEST_OF, 1, (uint32_t[]){BASE, 70 * 4096}, 2);
    for (uint32_t at = 0; at < 70;) {
        uint32_t size;
        const uint8_t *body = next(&size);
        assert(body && body[0] == STUB_DIGESTS && load_u32(body + 2) == BASE + at * 4096);
        for (uint32_t i = 6; i < size; i += STUB_DIGEST, ++at) {
            assert(load_u32(body + i) == sf_crc32(0, nor + at * 1024, 4096));
        }
    }
    static uint8_t copy[120000];
    uint32_t at = 0, blank = 0;
    memset(copy, 0, sizeof(copy));
    send_words(STUB_READ, 2, (uint32_t[]){BASE + 3, sizeof(copy)}, 2);
    while (at < sizeof(copy)) {
        uint32_t size;
        const uint8_t *body = next(&size);
        assert(body && load_u32(body + 2) == BASE + 3 + at);
        if (body[0] == STUB_BLANK) {
            memset(copy + at, 0xff, load_u32(body + 6));
            at += load_u32(body + 6);
            blank += load_u32(body + 6);
        } else {
            assert(body[0] == STUB_CONTENT);
            memcpy(copy + at, body + 6, size - 6);
            at += size - 6;
        }
    }
    assert(at == sizeof(copy) && blank > 90000);
    assert(!memcmp(copy, (uint8_t *)nor + 3, sizeof(copy)));
    uint32_t size;
    assert(!next(&size));
}

static void test_write(unsigned loss)
{
    static uint8_t stream[sizeof(image) + STUB_STREAM_HEADER];
    static uint32_t before[NOR_SIZE / 4];
    start();
    lose_every = loss;
    for (unsigned i = 0; i < NOR_SIZE / 4; ++i) {
        nor[i] = i * 0x9e3779b9u;
    }
    memset(nor + 0x30000 / 4, 0xff, 0x10000); /* Erased already. */
    memcpy(before, nor, sizeof(nor));

    /* Raw, longer than both rings, over extents that need every erase size. */
    make_image(image, sizeof(image));
    memset(image + 8192, 0xff, 4096);
    const uint32_t extents[] = {BASE + 0x1000, 0x27000,        BASE + 0x30000,
                                0x10000,       BASE + 0x80000, sizeof(image) - 0x37000};
    put_header(stream, STUB_RAW, 0, sizeof(image));
    memcpy(stream + STUB_STREAM_HEADER, image, sizeof(image));
    erases = programs = 0;
    assert(write_stream(20, extents, 3, stream, sizeof(stream)) == STUB_E_NONE);
    const uint8_t *flash = (const uint8_t *)nor;
    uint32_t at = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const uint32_t offset = extents[2 * i] - BASE;
        assert(!memcmp(flash + offset, image + at, extents[2 * i + 1]));
        at += extents[2 * i + 1];
        memcpy(before + offset / 4, nor + offset / 4, extents[2 * i + 1]);
    }
    assert(!memcmp(before, nor, sizeof(nor)));
    /* 7 sectors, 32 KiB, 64 KiB, 32 KiB, no erase for the blank block, then 16 blocks and
     * the rest of 0x1c9000 bytes or fewer. */
    assert(programs == sizeof(image) / 256 - 16);

    /* Compressed, with a repeated request at the end. */
    memcpy(stream + STUB_STREAM_HEADER, packed, sizeof(packed));
    put_header(stream, STUB_LZMA_THUMB, packed_props, sizeof(packed));
    const uint32_t code[] = {BASE + 0x10000, 12288};
    assert(write_stream(21, code, 1, stream, STUB_STREAM_HEADER + sizeof(packed)) == STUB_E_NONE);
    make_image(image, 12288);
    assert(!memcmp(flash + 0x10000, image, 12288));
    lose_every = 0;
    reply_out = reply_in;
    erases = 0;
    send_words(STUB_WRITE, 21, code, 2);
    assert(expect(STUB_PROGRESS, 21, 14)[12] == STUB_DONE && !erases);

    /* Erase. */
    send_words(STUB_ERASE, 22, (uint32_t[]){BASE + 0x8000, 0x18000}, 2);
    const uint8_t *progress;
    do {
        progress = expect(STUB_PROGRESS, 22, 14);
    } while (progress[12] == STUB_RUNNING);
    assert(progress[12] == STUB_DONE && load_u32(progress + 8) == 0x18000 && erases == 2);
    for (unsigned i = 0x8000 / 4; i < 0x20000 / 4; ++i) {
        assert(nor[i] == UINT32_MAX);
    }
}

static void test_failures(void)
{
    static uint8_t stream[STUB_STREAM_HEADER + sizeof(packed)];
    const uint32_t extent[] = {BASE, 12288};
    start();
    put_header(stream, 9, 0, 100);
    assert(write_stream(30, extent, 1, stream, 108) == STUB_E_STREAM);
    put_header(stream, STUB_RAW, 0, 4096);
    assert(write_stream(31, extent, 1, stream, 108) == STUB_E_STREAM);
    put_header(stream, STUB_LZMA, packed_props, 1000); /* Ends too early. */
    memcpy(stream + STUB_STREAM_HEADER, packed, 1000);
    assert(write_stream(32, extent, 1, stream, 1008) == STUB_E_STREAM);

    /* Other jobs have to wait, and a NOR that never answers ends the job. */
    settle();
    reply_out = reply_in;
    memset(nor, 0, sizeof(nor));
    send_words(STUB_WRITE, 33, extent, 2);
    expect(STUB_PROGRESS, 33, 14);
    stuck = true;
    send_words(STUB_ERASE, 34, extent, 2);
    assert(*expect(STUB_ERROR, 34, 1) == STUB_E_BUSY);
    now += 5000;
    send(STUB_DATA, 33, (uint8_t[4]){0}, 4);
    const uint8_t *progress = expect(STUB_PROGRESS, 33, 14);
    assert(progress[12] == STUB_FAILED && progress[13] == STUB_E_TIMEOUT);
    stuck = false;
}

static void test_chip_erase(void)
{
    start();
    send_words(STUB_ERASE_CHIP, 60, NULL, 0);
    assert(*expect(STUB_ERROR, 60, 1) == STUB_E_REQUEST);
    send_words(STUB_ERASE_CHIP, 61, (uint32_t[]){0x60000000}, 1);
    assert(*expect(STUB_ERROR, 61, 1) == STUB_E_NO_NOR);
    send_words(STUB_BAUD, 62, (uint32_t[]){3000000}, 1);
    expect(STUB_OK, 62, 0);

    /* The NOR is silent for minutes and so is the host, but the stub reports all the time. */
    memset(nor, 0, sizeof(nor));
    erases = chip_erases = 0;
    send_words(STUB_ERASE_CHIP, 63, (uint32_t[]){BASE + 0x1000}, 1);
    const uint8_t *progress = expect(STUB_PROGRESS, 63, 14);
    assert(progress[12] == STUB_RUNNING);
    uint32_t size;
    unsigned reports = 0;
    for (unsigned i = 0; i < 200000 / 10; ++i) {
        now += 10;
        stub_poll();
        while (reply_out != reply_in) {
            progress = expect(STUB_PROGRESS, 63, 14);
            assert(progress[12] == STUB_RUNNING && !load_u32(progress + 8));
            ++reports;
        }
    }
    assert(reports == 200000 / 200 && baud == 3000000);

    /* A repeated request does not start another erase, and other jobs have to wait. */
    send_words(STUB_ERASE_CHIP, 63, (uint32_t[]){BASE + 0x1000}, 1);
    assert(expect(STUB_PROGRESS, 63, 14)[12] == STUB_RUNNING);
    send_words(STUB_PROBE, 64, (uint32_t[]){BASE}, 1);
    assert(*expect(STUB_ERROR, 64, 1) == STUB_E_BUSY);

    stuck = false;
    progress = expect(STUB_PROGRESS, 63, 14);
    assert(progress[12] == STUB_DONE && load_u32(progress + 8) == NOR_SIZE);
    assert(chip_erases == 1 && !erases && nor[0] == UINT32_MAX);
    now += 1000;
    stub_poll();
    assert(!next(&size)); /* The reports end with the job. */

    /* The next host meets a NOR that still erases. */
    start();
    restarted = true;
    send_words(STUB_PROBE, 65, (uint32_t[]){BASE}, 1);
    assert(*expect(STUB_ERROR, 65, 1) == STUB_E_BUSY);
    restarted = false;
    send_words(STUB_PROBE, 66, (uint32_t[]){BASE}, 1);
    expect(STUB_NOR, 66, 12);
}

static void test_baud(void)
{
    uint32_t size;
    start();
    send_words(STUB_BAUD, 40, (uint32_t[]){7000000}, 1);
    assert(*expect(STUB_ERROR, 40, 1) == STUB_E_BAUD);
    /* The rate falls back when nothing readable arrives. */
    send_words(STUB_BAUD, 41, (uint32_t[]){3000000}, 1);
    expect(STUB_OK, 41, 0);
    assert(baud == 3000000);
    now += 200;
    stub_poll();
    assert(baud == STUB_START_BAUD);
    /* A valid frame keeps it until the host falls silent. */
    send_words(STUB_BAUD, 42, (uint32_t[]){3000000}, 1);
    expect(STUB_OK, 42, 0);
    send(STUB_HELLO, 43, NULL, 0);
    expect(STUB_INFO, 43, 24);
    now += 2500;
    stub_poll();
    assert(baud == 3000000);
    now += 1000;
    stub_poll();
    assert(baud == STUB_START_BAUD && !next(&size));
}

static void test_silence(void)
{
    static uint8_t data[4 + STUB_DATA_MAX];
    const uint32_t extent[] = {BASE, 0x40000};
    start();
    memset(nor, 0, sizeof(nor));
    send_words(STUB_BAUD, 45, (uint32_t[]){3000000}, 1);
    expect(STUB_OK, 45, 0);

    /* The NOR takes far longer than the host may be silent. */
    static const uint8_t tiny[] = {STUB_RAW, 0, 0, 0, 0, 0, 1, 0};
    const uint32_t small[] = {BASE, 0x10000};
    send_words(STUB_WRITE, 46, small, 2);
    uint32_t sent = 0;
    while (sent < 0x10000 + sizeof(tiny)) {
        uint32_t n = 0x10000 + sizeof(tiny) - sent;
        n = n < STUB_DATA_MAX ? n : STUB_DATA_MAX;
        n = !sent ? sizeof(tiny) : n;
        put_u32(data, sent);
        memset(data + 4, 0x21, n);
        if (!sent) {
            memcpy(data + 4, tiny, n);
        }
        send(STUB_DATA, 46, data, 4 + n);
        sent += n;
        stub_poll();
    }
    const uint32_t begin = now;
    page_polls = 24;
    while (writer_running()) {
        now += 5; /* Below the limit of a page program. */
        stub_poll();
    }
    page_polls = 3;
    assert(now - begin > 3000 && baud == 3000000 && writer_progress().state == STUB_DONE);
    assert(nor[0x10000 / 4 - 1] == 0x21212121);

    /* So does a long answer. */
    reply_out = reply_in;
    const uint32_t from = now;
    send_words(STUB_READ, 49, (uint32_t[]){BASE, NOR_SIZE}, 2);
    for (uint32_t at = 0; at < NOR_SIZE; at += STUB_DATA_MAX) {
        assert(load_u32(expect(STUB_CONTENT, 49, 4 + STUB_DATA_MAX)) == BASE + at);
        now += 7; /* 2 KB at 3 Mbaud. */
    }
    assert(now - from > 3000 && baud == 3000000);

    /* A host that is gone in the middle leaves a stub that serves the next one. */
    reply_out = reply_in;
    send_words(STUB_WRITE, 47, extent, 2);
    expect(STUB_PROGRESS, 47, 14);
    settle_erases();
    assert(writer_running());
    now += 3100;
    stub_poll();
    assert(baud == STUB_START_BAUD && writer_progress().state == STUB_FAILED);
    settle();
    reply_out = reply_in;
    send_words(STUB_PROBE, 48, (uint32_t[]){BASE}, 1);
    expect(STUB_NOR, 48, 12);
}

_Noreturn void leave_reset(void)
{
    assert(resets == 1);
    puts("flash stub: PASS");
    exit(0);
}

int main(void)
{
    srand(1);
    test_frames();
    test_lzma();
    test_requests();
    test_queries();
    test_write(0);
    test_write(13);
    test_write(4);
    test_failures();
    test_chip_erase();
    test_baud();
    test_silence();
    start();
    send(STUB_RESET, 50, NULL, 0);
    uint32_t size;
    next(&size);
    return 1; /* The reset did not happen. */
}
