#ifndef SF_FAULT_H
#define SF_FAULT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One terminal exception. sf_fault_record in the ELF gives a debugger the same
 * data. frame is meaningful unless cfsr reports a stacking error (bits 4, 12)
 * or a stack limit violation (bit 20). */
typedef struct {
    uint32_t magic;
    uint32_t exception; /* IPSR: 2 NMI, 3 HardFault, 16 + n for an unhandled IRQ. */
    uint32_t exc_return;
    uint32_t cfsr, hfsr, mmfar, bfar;
    uint32_t sp;       /* Address of the exception frame. */
    uint32_t r4_11[8]; /* Callee-saved registers at the exception. */
    uint32_t frame[8]; /* r0-r3, r12, lr, pc, xpsr. */
    uint32_t check;
} sf_fault_record_t; /* 100 bytes */

/* The last fault since power-on, or NULL. The record survives a CPU reset only
 * when the ROM and bootloader leave the retained window untouched. */
const sf_fault_record_t *sf_fault_last(void);
void sf_fault_clear(void);

/* Format the record as short ASCII lines. Safe in the report hook. */
void sf_fault_print(const sf_fault_record_t *record, void (*write)(const char *text));

/* Link-time hooks. Both run in the exception with interrupts masked, once.
 * Report must poll its hardware and return. Reset must not return.
 * The console component and the Lab and SF32LB57-LCD runners define sf_fault_report,
 * so an application defines it only in an image without them. Both have weak
 * defaults. Define them in a file that is linked anyway, such as the one with
 * sf_app_main, or in a cc_library with alwayslink = True. The linker silently
 * drops a file that contains only a hook from an ordinary library. */
void sf_fault_report(const sf_fault_record_t *record);
void sf_fault_reset(void);

#ifdef __cplusplus
}
#endif

#endif
