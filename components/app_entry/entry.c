#include "components/runtime/api.h"
#include "components/app_entry/runner.h"
#include "components/cmsis/cm33.h"

#ifdef SF_CONFIGURE_CONSOLE
#include "components/console/console.h"
#include "components/log/log.h"
#endif
#ifdef SF_CONFIGURE_PSRAM
#include "components/app_entry/psram.h"
#include "components/psram/psram.h"
#endif
#ifdef SF_CONFIGURE_MPU
#include "components/mpu/mpu.h"
#endif
#ifdef SF_CONFIGURE_MEMORY
#include "components/memory/memory.h"

extern const sf_mem_region_t sf_heap_regions[];
extern const size_t sf_heap_region_count;
#endif

/* A debugger can read the result without a console or test fixture. */
volatile int sf_exit_status = -1;

__attribute__((weak)) int sf_runner_start(void)
{
    return 0;
}

__attribute__((weak)) int sf_runner_finish(int status)
{
    return status;
}

static _Noreturn void finish(int status)
{
    sf_exit_status = sf_runner_finish(status);
    __disable_irq();
    for (;;) {
        __WFI();
    }
}

static void run(void)
{
    finish(sf_app_main());
}

/* Emitted from the image's fault policy. Absent means halt. */
extern const bool sf_fault_resets __attribute__((weak));

/* A startup failure follows the fault policy, because the application had no
 * chance to start a watchdog. */
static _Noreturn void abort_startup(int status)
{
#ifdef SF_CONFIGURE_CONSOLE
    char text[13]; /* A runner hook can return any int. */
    char *p = text + sizeof(text);
    unsigned value = status < 0 ? 0u - (unsigned)status : (unsigned)status;
    *--p = '\0';
    *--p = '\n';
    do {
        *--p = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    if (status < 0) {
        *--p = '-';
    }
    sf_log_write("startup failed, status ");
    sf_log_write(p);
#endif
    if (&sf_fault_resets && sf_fault_resets) {
        sf_exit_status = sf_runner_finish(status);
        __builtin_trap();
    }
    finish(status);
}

/* Startup calls this before the static constructors, which may allocate. */
void sf_prepare_memory(void)
{
#ifdef SF_CONFIGURE_CONSOLE
    (void)sf_console_open(); /* Diagnostics only. The application runs without it. */
#endif
#ifdef SF_CONFIGURE_PSRAM
    if (!sf_app_prepare_psram() || !sf_psram_init()) {
        abort_startup(8);
    }
#endif
#ifdef SF_CONFIGURE_MPU
    if (!sf_mpu_init()) {
        abort_startup(9);
    }
#endif
#ifdef SF_CONFIGURE_MEMORY
    if (!sf_mem_init(sf_heap_regions, sf_heap_region_count)) {
        abort_startup(7);
    }
#endif
}

_Noreturn void sf_entry(void)
{
    int status = sf_runner_start();
    if (status) {
        abort_startup(status);
    }
    sf_runtime_start(run);
}
