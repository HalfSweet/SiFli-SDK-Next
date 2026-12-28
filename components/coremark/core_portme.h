#ifndef CORE_PORTME_H
#define CORE_PORTME_H

#include <stddef.h>
#include <stdint.h>

typedef uint8_t ee_u8;
typedef int16_t ee_s16;
typedef uint16_t ee_u16;
typedef int32_t ee_s32;
typedef uint32_t ee_u32;
typedef uintptr_t ee_ptr_int;
typedef size_t ee_size_t;
typedef uint32_t CORE_TICKS;

#define align_mem(p)       ((void *)(((ee_ptr_int)(p) + 3U) & ~(ee_ptr_int)3U))
#define HAS_FLOAT          1
#define HAS_STDIO          0
#define HAS_PRINTF         0
#define MAIN_HAS_NOARGC    1
#define MAIN_HAS_NORETURN  0
#define MAIN_FUNC_NAME     coremark_main
#define SEED_METHOD        SEED_VOLATILE
#define MEM_METHOD         MEM_STATIC
#define STATIC_MEMBLK_ATTR _Alignas(4)
#define MULTITHREAD        1
_Static_assert(TOTAL_DATA_SIZE == 2000, "CoreMark requires the 2K input set");
#define MEM_LOCATION "Internal SRAM (static)"
#ifdef __clang__
#define COMPILER_VERSION "ATfE Clang " __clang_version__
#else
#define COMPILER_VERSION "GCC " __VERSION__
#endif
#if defined(__FAST_MATH__)
#define COREMARK_OPT "-Ofast"
#elif defined(__OPTIMIZE_SIZE__)
#define COREMARK_OPT "-Os"
#else
#define COREMARK_OPT "-O3"
#endif
#ifdef __ARM_PCS_VFP
#define COREMARK_ABI "-mfpu=fpv5-sp-d16 -mfloat-abi=hard"
#else
#define COREMARK_ABI "-mfloat-abi=soft"
#endif
#define COMPILER_FLAGS COREMARK_OPT " -mcpu=cortex-m33 -mthumb " COREMARK_ABI

typedef struct {
    ee_u8 portable_id;
} core_portable;

extern ee_u32 default_num_contexts;
void portable_init(core_portable *port, int *argc, char *argv[]);
void portable_fini(core_portable *port);
int ee_printf(const char *fmt, ...);
int coremark_main(void);

#endif
