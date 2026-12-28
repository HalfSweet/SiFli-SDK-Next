#pragma once

#include <stdint.h>

/* CH2 is reserved by the board. Both addresses name the same HP SRAM bytes. */
typedef struct {
    uint32_t request;
    uint32_t challenge;
    uint32_t response;
    uint32_t cpuid;
    uint32_t vtor;
    uint32_t completed;
} sf57_boot_message_t;

#define SF57_BOOT_REQUEST 0x53464231u
#define SF57_BOOT_DONE    0x4c504f4bu

static inline uint32_t sf57_reply(uint32_t challenge)
{
    return ((challenge << 7) | (challenge >> 25)) ^ 0x4c435055u;
}
