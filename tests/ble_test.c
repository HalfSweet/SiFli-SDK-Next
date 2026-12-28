/* Real H4 client over a fragmented host-side controller and the ROM ring ABI. */
#include "components/bluetooth/beacon.h"
#include "components/hci/hci.h"
#include "components/runtime/time.h"
#include "components/ble_controller/queue.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static void queue_test(void)
{
    sf57_ring_t q = {.capacity = 492};
    uint8_t src[492], dst[492];
    for (size_t i = 0; i < sizeof(src); ++i) {
        src[i] = (uint8_t)i;
    }
    CHECK(!sf57_receive(&q, dst, sizeof(dst)));
    CHECK(sf57_publish(&q, src, sizeof(src)));
    CHECK(q.write == 0xffff && !sf57_publish(&q, src, 1));
    CHECK(sf57_receive(&q, dst, 490) == 490 && !memcmp(dst, src, 490));
    CHECK(!sf57_publish(&q, src, 491));
    CHECK(sf57_publish(&q, src, 3));
    CHECK(sf57_receive(&q, dst, sizeof(dst)) == 5);
    CHECK(!memcmp(dst, src + 490, 2) && !memcmp(dst + 2, src, 3));
    CHECK(q.read == q.write && q.read == 0x3ffff);
    CHECK(sf57_publish(&q, src, sizeof(src)) && q.write == 0x30000);
    CHECK(sf57_receive(&q, dst, sizeof(dst)) == 492 && !memcmp(dst, src, sizeof(src)));
    const uint32_t corrupt[] = {1, 492u << 16, 2u << 16, (4u << 16) | 0xffff};
    for (size_t i = 0; i < sizeof(corrupt) / sizeof(corrupt[0]); ++i) {
        q.write = corrupt[i];
        CHECK(sf57_receive(&q, dst, 1) == -1 && !sf57_publish(&q, src, 1));
    }
    q.write = q.read;
    q.capacity = 512;
    CHECK(sf57_receive(&q, dst, 1) == -1 && !sf57_publish(&q, src, 1));
}

static sf57_ring_t rx;
static unsigned slept, writes;
static uint16_t opcodes[16];
static enum { NORMAL, WRONG_OPCODE, CONTROLLER_ERROR, NO_REPLY, BAD_REPORT } fault;

void sf_sleep_ms(uint32_t ms)
{
    slept += ms;
    CHECK(slept < 1000);
}

int sf_hci_read(uint8_t *out, size_t capacity)
{
    return sf57_receive(&rx, out, capacity > 2 ? 2 : capacity);
}

static void reply(uint16_t opcode)
{
    uint8_t event[] = {
        4,    0x0e, 4, 1, (uint8_t)opcode, (uint8_t)(opcode >> 8), 0, 0x11, 0x0b, 3, 0x11,
        0x4c, 0x0a, 0, 0};
    if (opcode == 0x1001 || opcode == 0x2018) {
        event[2] += 8;
    }
    if (fault == WRONG_OPCODE) {
        event[4] ^= 1;
    }
    if (fault == CONTROLLER_ERROR) {
        event[6] = 0x0c;
    }
    if (fault != NO_REPLY) {
        CHECK(sf57_publish(&rx, event, 3u + event[2]));
    }
}

bool sf_hci_write(const uint8_t *command, size_t size)
{
    CHECK(size >= 4 && command[0] == 1 && size == 4u + command[3]);
    CHECK(writes < sizeof(opcodes) / sizeof(opcodes[0]));
    uint16_t op = command[1] | (command[2] << 8);
    opcodes[writes++] = op;
    const uint8_t *params = command + 4;
    if (op == 0x2005) {
        CHECK(size == 10 && (params[5] & 0xc0) == 0xc0);
    } else if (op == 0x2006) {
        CHECK(size == 19 && params[0] == 0x40 && params[1] == 1);
        CHECK(params[4] == 3 && params[5] == 1 && params[13] == 7);
    } else if (op == 0x2008) {
        const uint8_t adv[] = {7, 2, 1, 6, 3, 9, '5', '7'};
        CHECK(size == 36 && !memcmp(params, adv, sizeof(adv)));
    } else if (op == 0x200a) {
        CHECK(size == 5 && params[0] == 1);
    } else if (op == 0x200b) {
        CHECK(size == 11 && params[0] == 0);
    }
    reply(op);
    if (op == 0x200c && params[0]) {
        uint8_t report[] = {4, 0x3e, 12, 2, 1, 3, 1, 0, 0, 0, 0, 0, 0, 0, 0xd0};
        if (fault == BAD_REPORT) {
            report[13] = 31;
        }
        CHECK(sf57_publish(&rx, report, sizeof(report)));
    }
    return true;
}

static void ready(void)
{
    rx = (sf57_ring_t){.capacity = 492};
    slept = writes = 0;
    fault = NORMAL;
    reply(0xfc11);
}

int main(void)
{
    queue_test();
    sf_ble_info_t info;
    sf_ble_config_t config = {.name = "57", .interval = 320};
    ready();
    CHECK(sf_ble_beacon_start(&info, &config));
    const uint16_t startup[] = {0x0c03, 0x1001, 0x2018, 0x2005, 0x2006, 0x2008, 0x200a};
    CHECK(info.commands == 7 && writes == 7 && !memcmp(opcodes, startup, sizeof(startup)));
    CHECK(!info.reports && !slept && info.manufacturer == 0x0a4c && info.revision == 0x030b);
    CHECK(sf_ble_beacon_check(&info) && info.commands == 8);
    config.scan_ms = 2;
    ready();
    CHECK(sf_ble_beacon_start(&info, &config));
    CHECK(info.commands == 12 && info.reports == 1 && slept == 2);
    CHECK(opcodes[7] == 0x200c && opcodes[8] == 0x200c);
    for (int i = WRONG_OPCODE; i <= BAD_REPORT; ++i) {
        ready();
        fault = i;
        CHECK(!sf_ble_beacon_start(&info, &config));
        if (fault == CONTROLLER_ERROR) {
            CHECK(info.status == 0x0c && info.last_opcode == 0x0c03);
        }
        if (fault == NO_REPLY) {
            CHECK(slept == 500);
        }
    }
    ready();
    config.interval = 159;
    CHECK(!sf_ble_beacon_start(&info, &config) && !writes);
    config.interval = 320;
    config.name = "123456789012345678901234567";
    CHECK(!sf_ble_beacon_start(&info, &config) && !writes);
    return 0;
}
