#include "components/fault/fault.h"
#include "components/cmsis/cm33.h"

#include <stddef.h>

#define MAGIC 0x544c4641u /* "AFLT" */

/* The linker keeps this section outside every startup copy and zero range. */
__attribute__((section(".sf_retained"), used)) sf_fault_record_t sf_fault_record;

/* Emitted from the image's fault policy. Absent means halt. */
extern const bool sf_fault_resets __attribute__((weak));

__attribute__((weak)) void sf_fault_report(const sf_fault_record_t *record)
{
    (void)record;
}

__attribute__((weak)) void sf_fault_reset(void)
{
    NVIC_SystemReset();
}

static uint32_t checksum(void)
{
    const uint32_t *word = (const uint32_t *)&sf_fault_record;
    uint32_t sum = 0;
    for (unsigned i = 0; i < offsetof(sf_fault_record_t, check) / 4; ++i) {
        sum = ((sum << 1) | (sum >> 31)) ^ word[i];
    }
    return ~sum;
}

const sf_fault_record_t *sf_fault_last(void)
{
    bool valid = sf_fault_record.magic == MAGIC && sf_fault_record.check == checksum();
    return valid ? &sf_fault_record : NULL;
}

void sf_fault_clear(void)
{
    sf_fault_record.magic = 0;
}

/* The entry stub already saved r4-r11 and selected a usable main stack. */
__attribute__((used)) _Noreturn void sf_fault_capture(uint32_t exc_return, const uint32_t *frame)
{
    sf_fault_record_t *r = &sf_fault_record;
    r->magic = 0;
    r->exception = __get_IPSR();
    r->exc_return = exc_return;
    r->cfsr = SCB->CFSR;
    r->hfsr = SCB->HFSR;
    r->mmfar = SCB->MMFAR;
    r->bfar = SCB->BFAR;
    r->sp = (uint32_t)frame;
    /* A corrupt SP can point outside memory. HardFault priority ignores the
     * resulting bus error instead of locking up. */
    __set_FAULTMASK(1);
    SCB->CCR |= SCB_CCR_BFHFNMIGN_Msk;
    __DSB();
    __ISB();
    for (unsigned i = 0; i < 8; ++i) {
        r->frame[i] = frame[i];
    }
    __DSB();
    r->magic = MAGIC;
    r->check = checksum();
#if defined(SF_CM33_DCACHE)
    /* HardFault priority can bypass the MPU. The default map makes SRAM
     * write-back, and a reset discards dirty lines. */
    if (SCB->CCR & SCB_CCR_DC_Msk) {
        SCB_CleanDCache_by_Addr(r, sizeof(*r));
    }
#endif
    sf_fault_report(r);
    if (&sf_fault_resets && sf_fault_resets) {
        sf_fault_reset();
    }
    for (;;) {
        __WFI();
    }
}

static char *hex(char *out, const char *label, uint32_t value)
{
    while (*label) {
        *out++ = *label++;
    }
    for (int shift = 28; shift >= 0; shift -= 4) {
        *out++ = "0123456789abcdef"[(value >> shift) & 15];
    }
    return out;
}

void sf_fault_print(const sf_fault_record_t *r, void (*write)(const char *text))
{
    char line[64];
    char *end = hex(line, "FAULT exc=", r->exception);
    end = hex(end, " pc=", r->frame[6]);
    end = hex(end, " lr=", r->frame[5]);
    *end++ = '\n';
    *end = 0;
    write(line);
    end = hex(line, " cfsr=", r->cfsr);
    end = hex(end, " hfsr=", r->hfsr);
    end = hex(end, " mmfar=", r->mmfar);
    *end++ = '\n';
    *end = 0;
    write(line);
    end = hex(line, " bfar=", r->bfar);
    end = hex(end, " sp=", r->sp);
    *end++ = '\n';
    *end = 0;
    write(line);
}
