/* The stream header, big-endian. ezipc/stream.py describes all fields. */
#include "components/ezip/ezip.h"

enum { SOLID = 0x10, BLOCKS = 0x40, ANIMATED = 0x50, HEADER = 16, FRAME = 30, PALETTE = 3 };

static uint32_t field(const uint8_t *at, unsigned size)
{
    uint32_t value = 0;
    while (size--) {
        value = value << 8 | *at++;
    }
    return value;
}

/* Where the header and the palette end. */
static const uint8_t *body(const uint8_t *header)
{
    size_t colors = (header[4] & 0x0f) == PALETTE ? (header[13] ? header[13] : 256u) : 0;
    return header + HEADER + 4 * colors;
}

sf_err_t sf_ezip_get_info(const void *stream, sf_ezip_info_t *out)
{
    static const struct {
        uint8_t depth, pixel_size, format;
    } types[] = {
        [0] = {8, 1, SF_EZIP_L8},      [2] = {8, 3, SF_EZIP_RGB888},
        [4] = {8, 2, SF_EZIP_AL88},    [6] = {8, 4, SF_EZIP_ARGB8888},
        [8] = {16, 2, SF_EZIP_RGB565}, [12] = {24, 3, SF_EZIP_ARGB8565},
    };
    const uint8_t *header = stream;
    if (!stream || ((uintptr_t)stream & 3u) || !out) {
        return SF_ERR_INVALID_ARG;
    }
    unsigned mode = header[4] & 0xf0, type = header[4] & 0x0f, depth = header[5];
    sf_ezip_info_t info = {
        .stream_size = field(header, 4),
        .width = (uint16_t)field(header + 8, 2),
        .height = (uint16_t)field(header + 10, 2),
        .window = (uint16_t)field(header + 6, 2),
    };
    if (type == PALETTE && (depth == 2 || depth == 4 || depth == 8)) {
        info.format = SF_EZIP_ARGB8888;
        info.pixel_size = 4;
    } else if (type < sizeof(types) / sizeof(types[0]) && types[type].depth &&
               types[type].depth == depth) {
        info.format = (sf_ezip_format_t)types[type].format;
        info.pixel_size = types[type].pixel_size;
    } else {
        return SF_ERR_INVALID_ARG;
    }
    if ((mode != SOLID && mode != BLOCKS && mode != ANIMATED) || !info.width || !info.height ||
        info.stream_size <= HEADER) {
        return SF_ERR_INVALID_ARG;
    }
    if (mode == ANIMATED) {
        info.frames = field(body(header), 4);
        info.plays = field(body(header) + 4, 4);
        if (!info.frames || info.frames > info.stream_size / FRAME) {
            return SF_ERR_INVALID_ARG;
        }
    }
    if (mode == BLOCKS) {
        info.block_rows = (uint16_t)field(body(header), 2);
        /* The decoder of SF32LB57 hangs on a window of a stream with other heights. */
        if (!info.block_rows || (info.block_rows & (info.block_rows - 1u))) {
            return SF_ERR_INVALID_ARG;
        }
    }
    *out = info;
    return SF_OK;
}

sf_err_t sf_ezip_get_frame(const void *stream, uint32_t frame, sf_ezip_frame_t *out)
{
    sf_ezip_info_t info;
    sf_err_t err = sf_ezip_get_info(stream, &info);
    if (err != SF_OK || !out || frame >= info.frames) {
        return SF_ERR_INVALID_ARG;
    }
    /* The decoder follows all of these numbers without a check. A wrong one can send it to any
     * address, where not even its reset helps. */
    const uint8_t *begin = stream, *table = body(begin) + 8;
    size_t first = (size_t)(table - begin) + 4 * (size_t)info.frames;
    uint32_t offset = field(table + 4 * (size_t)frame, 4);
    if ((offset & 3u) || offset < first || offset > info.stream_size ||
        info.stream_size - offset < FRAME) {
        return SF_ERR_INVALID_ARG;
    }
    const uint8_t *header = begin + offset;
    uint32_t width = field(header + 4, 4), height = field(header + 8, 4);
    uint32_t x = field(header + 12, 4), y = field(header + 16, 4);
    uint32_t delay = field(header + 20, 2), unit = field(header + 22, 2);
    if (field(header, 4) != frame || !width || !height || x >= info.width || y >= info.height ||
        width > info.width - x || height > info.height - y || header[24] > SF_EZIP_RESTORE ||
        header[25] > 1 || field(header + 26, 4) > info.stream_size - offset - FRAME) {
        return SF_ERR_INVALID_ARG;
    }
    *out = (sf_ezip_frame_t){
        .area = {(uint16_t)x, (uint16_t)y, (uint16_t)width, (uint16_t)height},
        .delay_ms = delay * 1000u / (unit ? unit : 100u),
        .dispose = (sf_ezip_dispose_t)header[24],
        .blend = header[25] != 0,
    };
    return SF_OK;
}
