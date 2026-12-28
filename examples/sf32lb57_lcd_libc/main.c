#include "components/log/log.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include <errno.h>
#include <limits.h>
#include <picolibc.h>
#include <setjmp.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CHECK_FREERTOS
#include "FreeRTOS.h"
#include "task.h"
#elif defined(CHECK_RTX5)
#include "rtx_os.h"
#endif

/* Both the boot context and new tasks need the initialized rand state in
 * .tdata and the zero-filled errno in .tbss. */
static bool fresh_state(void)
{
    if (errno != 0) {
        return false;
    }
    int initial = rand();
    srand(1);
    return initial == rand();
}

static bool check_library(void)
{
    char *end;
    long value = strtol("2147483648", &end, 10);
    if (value != LONG_MAX || errno != ERANGE || *end != '\0') {
        return false;
    }
    errno = 0;

    /* RF calibration uses the same nonlocal jump on both compilers. */
    jmp_buf context;
    switch (setjmp(context)) {
    case 0:
        longjmp(context, 11);
    case 11:
        break;
    default:
        return false;
    }

    static const char expected[] = "Picolibc " __PICOLIBC_VERSION__ " PASS 5.50\n";
    char line[sizeof(expected)];
    int length = snprintf(line, sizeof(line), "Picolibc %s PASS %.2f\n", __PICOLIBC_VERSION__,
                          strtol("11", NULL, 10) / 2.0);
    if (length != (int)sizeof(expected) - 1 || strcmp(line, expected) != 0) {
        return false;
    }
    sf_log_write(line);
    return true;
}

#if defined(CHECK_FREERTOS) || defined(CHECK_RTX5)
enum { WAITING, READY, RESUME, PASSED, FAILED };
static atomic_uint phase;

static bool wait_for(unsigned state)
{
    for (unsigned ms = 0; ms < 250; ++ms) {
        unsigned current = atomic_load(&phase);
        if (current == state || current == FAILED) {
            return current == state;
        }
        sf_sleep_ms(1);
    }
    return false;
}

static void worker(void *arg)
{
    bool ok = fresh_state() && &errno != arg;
    errno = EINVAL;
    atomic_store(&phase, ok ? READY : FAILED);
    if (ok) {
        ok = wait_for(RESUME) && errno == EINVAL;
        atomic_store(&phase, ok ? PASSED : FAILED);
    }
    for (;;) {
        sf_sleep_ms(1000);
    }
}

static bool check_threads(void)
{
    errno = ERANGE;
#ifdef CHECK_FREERTOS
    static StaticTask_t tcb;
    static StackType_t stack[512];
    if (!xTaskCreateStatic(worker, "check", 512, &errno, tskIDLE_PRIORITY + 1, stack, &tcb)) {
        return false;
    }
#else
    static osRtxThread_t tcb;
    static uint64_t stack[256];
    const osThreadAttr_t attr = {
        .name = "check",
        .cb_mem = &tcb,
        .cb_size = sizeof(tcb),
        .stack_mem = stack,
        .stack_size = sizeof(stack),
    };
    if (!osThreadNew(worker, &errno, &attr)) {
        return false;
    }
#endif
    if (!wait_for(READY) || errno != ERANGE) {
        return false;
    }
    errno = EDOM;
    atomic_store(&phase, RESUME);
    return wait_for(PASSED) && errno == EDOM;
}
#endif

int sf_app_main(void)
{
    if (!fresh_state() || !check_library()) {
        sf_log_write("Picolibc self-test failed\n");
        return 1;
    }
#if defined(CHECK_FREERTOS) || defined(CHECK_RTX5)
    if (!check_threads()) {
        sf_log_write("TLS isolation failed\n");
        return 1;
    }
    sf_log_write("TLS isolation PASS\n");
#endif
    return 0;
}
