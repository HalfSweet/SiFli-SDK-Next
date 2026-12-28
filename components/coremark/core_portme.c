#include "benchmark.h"
#include "coremark.h"
#include "components/cmsis/cm33.h"
#include "components/log/log.h"
#include <string.h>

ee_u32 default_num_contexts = 1;
volatile ee_s32 seed1_volatile;
volatile ee_s32 seed2_volatile;
volatile ee_s32 seed3_volatile = 0x66;
volatile ee_s32 seed4_volatile;
volatile ee_s32 seed5_volatile;

static uint32_t start_cycles;
static uint32_t elapsed_cycles;
static bool validated;

void portable_init(core_portable *port, int *argc, char *argv[])
{
    (void)argc;
    (void)argv;
    port->portable_id = 1;
}

void portable_fini(core_portable *port)
{
    port->portable_id = 0;
}

void start_time(void)
{
    __DSB();
    __ISB();
    start_cycles = DWT->CYCCNT;
}

void stop_time(void)
{
    __DSB();
    elapsed_cycles = DWT->CYCCNT - start_cycles;
}

CORE_TICKS get_time(void)
{
    return elapsed_cycles;
}

secs_ret time_in_secs(CORE_TICKS ticks)
{
    return (double)ticks / sf_clock_get_hz(SF_CLOCK_HCLK);
}

/* EEMBC returns zero even for CRC errors. Its success message is emitted
 * only after checking the three algorithms, data types and elapsed time. */
void sf_coremark_report(const char *text)
{
    static const char success[] = "Correct operation validated.";
    if (strncmp(text, success, sizeof(success) - 1) == 0) {
        validated = true;
    }
    sf_log_write(text);
}

static bool run_seed(int32_t seed)
{
    seed1_volatile = seed;
    seed2_volatile = seed;
    validated = false;
    coremark_main();
    return validated;
}

bool sf_coremark_run(uint32_t iterations)
{
    if (!iterations || iterations > INT32_MAX) {
        return false;
    }
    const uint32_t demcr = DCB->DEMCR;
    DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
    __DSB();
    __ISB();
    const uint32_t ctrl = DWT->CTRL;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    const uint32_t sample = DWT->CYCCNT;
    __DSB();
    __ISB();
    bool ready = !(ctrl & DWT_CTRL_NOCYCCNT_Msk) && sample != DWT->CYCCNT;
    bool ok = false;
    if (ready) {
        seed4_volatile = (ee_s32)iterations;
        ee_printf("HCPU clock (Hz)  : %lu\n", (unsigned long)sf_clock_get_hz(SF_CLOCK_HCLK));
        bool performance = run_seed(0);
        uint32_t cycles = elapsed_cycles;
        bool validation = run_seed(0x3415);
        ok = performance && validation;
        if (ok) {
            ee_printf("CoreMark/MHz     : %f\n", 1000000.0 * iterations / cycles);
        }
    } else {
        sf_log_write("CoreMark requires the DWT cycle counter\n");
    }
    DWT->CTRL = ctrl;
    DCB->DEMCR = demcr;
    return ok;
}
