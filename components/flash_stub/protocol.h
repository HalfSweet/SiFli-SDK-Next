#ifndef SF_FLASH_STUB_PROTOCOL_H
#define SF_FLASH_STUB_PROTOCOL_H

#include <stdint.h>

/* The wire format between the flash stub and its host. docs/flash-stub.md describes
 * the exchange. All integers are little-endian and all addresses are absolute. */

enum {
    STUB_VERSION = 1,
    STUB_START_BAUD = 1000000,

    STUB_SECTOR = 4096,
    STUB_PAGE = 256,
    STUB_DIGEST = 16, /* The first half of a SHA-256. */

    STUB_DATA_MAX = 2048,    /* Content of one DATA, CONTENT or DIGESTS frame. */
    STUB_EXTENT_MAX = 255,   /* Extents of one ERASE or WRITE. */
    STUB_FIFO = 64 * 1024,   /* Encoded bytes that the stub accepts ahead of the decoder. */
    STUB_DICT = 248 * 1024,  /* Longest LZMA match distance. */
    STUB_QUEUE = 256 * 1024, /* Decoded bytes, both the dictionary and the program queue. */
};

/* Every frame body is type, tag, payload and the CRC-32 of these. A reply carries the
 * tag of its request, so an answer to an earlier attempt is never taken for a new one. */
enum {
    /* Requests. All of them can be repeated after a lost reply. */
    STUB_HELLO = 0x01,     /* -> INFO */
    STUB_BAUD = 0x02,      /* rate -> OK at the old rate, then switch */
    STUB_PROBE = 0x03,     /* address -> NOR */
    STUB_DIGEST_OF = 0x04, /* address, size in whole sectors -> DIGESTS... */
    STUB_READ = 0x05,      /* address, size -> CONTENT or BLANK... */
    STUB_ERASE = 0x06,     /* {address, size}... -> PROGRESS... */
    STUB_WRITE = 0x07,     /* {address, size}... -> PROGRESS... */
    STUB_DATA = 0x08,      /* offset, bytes. Carries the tag of its WRITE. */
    STUB_RESET = 0x09,     /* -> OK, then a system reset */
    /* address -> PROGRESS... Erases the whole NOR with a single command. The NOR does not tell
     * how far it is, so done stays 0 until the end and PROGRESS repeats every 200 ms. */
    STUB_ERASE_CHIP = 0x0a,

    /* Replies. */
    STUB_OK = 0x80,
    STUB_ERROR = 0x81,    /* code */
    STUB_INFO = 0x82,     /* version, chip IDR, data max, extent max, FIFO, dictionary */
    STUB_NOR = 0x83,      /* base, size, JEDEC ID */
    STUB_DIGESTS = 0x84,  /* address, digests of consecutive sectors */
    STUB_CONTENT = 0x85,  /* address, bytes */
    STUB_BLANK = 0x86,    /* address, size. All bytes are 0xff. */
    STUB_PROGRESS = 0x87, /* received, limit, done, state, code */
};

/* An ERROR refuses a request. The same codes end a job in PROGRESS. */
enum {
    STUB_E_NONE = 0,
    STUB_E_REQUEST = 1, /* Unknown type or malformed payload. */
    STUB_E_RANGE = 2,   /* Unaligned, empty or outside the NOR. */
    STUB_E_NO_NOR = 3,  /* No NOR answers at this address. */
    STUB_E_BUSY = 4,    /* Another job runs, or the NOR ends one from before a restart. */
    STUB_E_STREAM = 5,  /* The encoded data is corrupt. */
    STUB_E_TIMEOUT = 6, /* The NOR did not finish an operation. */
    STUB_E_BAUD = 7,    /* The UART cannot run at this rate. */
};

/* PROGRESS.state */
enum {
    STUB_RUNNING = 0,
    STUB_GAP = 1, /* Running, but a frame is missing. Send again from received. */
    STUB_DONE = 2,
    STUB_FAILED = 3,
};

/* The stream of a WRITE begins with codec, LZMA properties, two zero bytes and the size
 * of what follows. It decodes to the content of the extents, one after another. */
enum { STUB_STREAM_HEADER = 8 };
enum {
    STUB_RAW = 0,
    STUB_LZMA = 1,       /* LZMA1 without header or end marker, lc + lp <= 3. */
    STUB_LZMA_THUMB = 2, /* The same after stub_thumb_encode() on every page. */
};

#endif
