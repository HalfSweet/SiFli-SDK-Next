/*
 * SPDX-FileCopyrightText: 2009-2021 Arm Limited
 * SPDX-License-Identifier: Apache-2.0
 *
 * Adapted from CMSIS 6.4.0, CMSIS/Core/Template/Device_M.
 * The ROM or debugger supplies the initial MSP and handoff clock.
 */
/* Both compilers use the SDK linker contract, without a hosted CRT. */
#define __INITIAL_SP    __StackTop
#define __STACK_LIMIT   __StackLimit
#define __PROGRAM_START sf_program_start
#include "components/cmsis/cm33.h"
#include "components/fault/fault.h"
#include <picotls.h>

#ifndef __PICOLIBC__
#error "Firmware requires the SDK Picolibc sysroot"
#endif

/* GCC 14's emulated TLS is incompatible with the library's native
 * thread pointer. Use Picolibc's errno accessor hook for this compiler. */
#ifdef __PICOLIBC_ERRNO_FUNCTION
extern uintptr_t __aeabi_read_tp(void);
extern const char __sf_errno_tpoff[];
int *sf_errno_location(void)
{
    return (int *)(__aeabi_read_tp() + (uintptr_t)__sf_errno_tpoff);
}
#endif

extern uint32_t __INITIAL_SP;
extern uint32_t __STACK_LIMIT;

extern sf_fault_record_t sf_fault_record;

__NO_RETURN void Reset_Handler(void);

/* Every unhandled exception is terminal. Record it before anything else can
 * overwrite the evidence. A task overflows its own PSP stack, but a damaged or
 * exhausted main stack must be replaced before calling C. */
__attribute__((naked)) void Default_Handler(void)
{
    __ASM volatile(".syntax unified              \n"
                   "cpsid i                      \n"
                   "mov   r0, lr                 \n" /* EXC_RETURN */
                   "tst   r0, #4                 \n"
                   "ite   eq                     \n"
                   "mrseq r1, msp                \n"
                   "mrsne r1, psp                \n"
                   "ldr   r2, =%c0               \n"
                   "stmia r2, {r4-r11}           \n"
                   "ldr   r2, =__StackTop        \n"
                   "mov   r3, sp                 \n"
                   "cmp   r3, r2                 \n"
                   "bhi   1f                     \n"
                   "ldr   r2, =__StackLimit + 512\n"
                   "cmp   r3, r2                 \n"
                   "bhs   2f                     \n"
                   "1: ldr r2, =__StackTop       \n"
                   "mov   sp, r2                 \n"
                   "2: b  sf_fault_capture       \n"
                   ".ltorg                       \n" : : "i"(&sf_fault_record.r4_11));
}

#define WEAK_HANDLER(name) void name(void) __WEAK __ALIAS("Default_Handler")
WEAK_HANDLER(NMI_Handler);
WEAK_HANDLER(HardFault_Handler);
WEAK_HANDLER(MemManage_Handler);
WEAK_HANDLER(BusFault_Handler);
WEAK_HANDLER(UsageFault_Handler);
WEAK_HANDLER(SecureFault_Handler);
WEAK_HANDLER(SVC_Handler);
WEAK_HANDLER(DebugMon_Handler);
WEAK_HANDLER(PendSV_Handler);
WEAK_HANDLER(SysTick_Handler);

#define SF_IRQ(number, name) WEAK_HANDLER(name##_IRQHandler);
#define SF_UNUSED_IRQS(first, last)
#include "components/cmsis/device_irqs.h"
#undef SF_UNUSED_IRQS
#undef SF_IRQ
#undef WEAK_HANDLER

/* Reserved system exceptions are zero. Trap all unassigned external IRQs. */
const VECTOR_TABLE_Type __VECTOR_TABLE[256] __VECTOR_TABLE_ATTRIBUTE __ALIGNED(1024) = {
    [0] = (VECTOR_TABLE_Type)&__INITIAL_SP,
    [1] = Reset_Handler,
    [2] = NMI_Handler,
    [3] = HardFault_Handler,
    [4] = MemManage_Handler,
    [5] = BusFault_Handler,
    [6] = UsageFault_Handler,
    [7] = SecureFault_Handler,
    [11] = SVC_Handler,
    [12] = DebugMon_Handler,
    [14] = PendSV_Handler,
    [15] = SysTick_Handler,
#define SF_IRQ(number, name)        [16 + name##_IRQn] = name##_IRQHandler,
#define SF_UNUSED_IRQS(first, last) [16 + (first)... 16 + (last)] = Default_Handler,
#include "components/cmsis/device_irqs.h"
#undef SF_UNUSED_IRQS
#undef SF_IRQ
};

/* No initialized globals are available until __PROGRAM_START runs. */
__attribute__((noinline)) void SystemInit(void)
{
    SCB->VTOR = (uint32_t)__VECTOR_TABLE;
#if defined(__ARM_PCS_VFP)
    _Static_assert(__FPU_PRESENT, "hard-float ABI requires an FPU");
    SCB->CPACR |= (3u << 20) | (3u << 22); /* Full access to CP10 and CP11. */
#endif
    __DSB();
    __ISB();
#if defined(SF_XIP) && defined(SF_CM33_ICACHE)
    /* Invalidates first. The default map makes NOR cacheable for fetches. */
    SCB_EnableICache();
#endif
}

/* Memory that constructors may use. The application entry overrides this. */
__attribute__((weak)) void sf_prepare_memory(void)
{
}

/* CMSIS word counts. Clang's default _start expects a separate runtime to
 * initialize RAM, while the SDK links the application entry directly. */
__STATIC_FORCEINLINE __NO_RETURN void sf_program_start(void)
{
    typedef struct {
        const uint32_t *src;
        uint32_t *dst;
        uint32_t words;
    } copy_region_t;
    typedef struct {
        uint32_t *dst;
        uint32_t words;
    } zero_region_t;
    extern const copy_region_t __copy_table_start__[], __copy_table_end__[];
    extern const zero_region_t __zero_table_start__[], __zero_table_end__[];
    typedef void (*const constructor_t)(void);
    /* The linker places .preinit_array directly before .init_array. */
    extern constructor_t __preinit_array_start[], __init_array_end[];
    extern void _start(void) __NO_RETURN;

    for (const copy_region_t *r = __copy_table_start__; r < __copy_table_end__; ++r) {
        for (uint32_t i = 0; i < r->words; ++i) {
            r->dst[i] = r->src[i];
        }
    }
    for (const zero_region_t *r = __zero_table_start__; r < __zero_table_end__; ++r) {
        for (uint32_t i = 0; i < r->words; ++i) {
            r->dst[i] = 0;
        }
    }
    extern unsigned char __tls_base[];
    _init_tls(__tls_base);
    _set_tls(__tls_base);
    sf_prepare_memory();
    for (constructor_t *f = __preinit_array_start; f < __init_array_end; ++f) {
        (*f)();
    }
    _start();
}

__NO_RETURN void Reset_Handler(void)
{
    __disable_irq();
    __set_PSP((uint32_t)&__INITIAL_SP);
    __set_MSPLIM((uint32_t)&__STACK_LIMIT);
    __set_PSPLIM((uint32_t)&__STACK_LIMIT);
    SystemInit();
    __PROGRAM_START();
}
