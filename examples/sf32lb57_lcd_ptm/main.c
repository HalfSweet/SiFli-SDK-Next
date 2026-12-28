#include "checksum.ptm.h"
#include "components/dma/dma.h"
#include "components/log/log.h"
#include "components/ptm/ptm_ins.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include "count.ptm.h"
#include "echo.pasm.h"
#include "pace.ptm.h"
#include "steps.ptm.h"
#include <stdatomic.h>

extern const uint32_t app_dma_channels;

#define CHECK(expression)                                                                          \
    do {                                                                                           \
        if (!(expression)) {                                                                       \
            SF_LOGE("ptm", "line %d: %s", __LINE__, #expression);                                  \
            return false;                                                                          \
        }                                                                                          \
    } while (0)

/* Load a program that ends, set one variable, run it and read two variables back. */
static bool run(const sf_ptm_program_t *program, sf_ptm_reg_t input, uint32_t value,
                sf_ptm_reg_t first, uint32_t *one, sf_ptm_reg_t second, uint32_t *two)
{
    sf_ptm_handle_t ptm;
    CHECK(sf_ptm_open(&sf_ptm1, &(sf_ptm_config_t){.core = program->core}, &ptm) == SF_OK);
    CHECK(sf_ptm_load(ptm, program) == SF_OK);
    CHECK(sf_ptm_set_reg(ptm, input, value) == SF_OK);
    CHECK(sf_ptm_start(ptm) == SF_OK);
    CHECK(sf_ptm_wait(ptm, 100) == SF_OK);
    CHECK(sf_ptm_get_reg(ptm, first, one) == SF_OK && sf_ptm_get_reg(ptm, second, two) == SF_OK);
    CHECK(sf_ptm_close(ptm) == SF_OK);
    return true;
}

static bool run_programs(void)
{
    uint32_t total, left, rounds, value, hits;
    CHECK(run(&ptmp_count, PTMP_COUNT_REG_TOTAL, 100, PTMP_COUNT_REG_TOTAL, &total,
              PTMP_COUNT_REG_TOTAL, &total));
    CHECK(run(&ptmp_pace, PTMP_PACE_REG_LEFT, 5, PTMP_PACE_REG_LEFT, &left, PTMP_PACE_REG_ROUNDS,
              &rounds));
    CHECK(run(&ptmp_steps, PTMP_STEPS_REG_VALUE, 5000, PTMP_STEPS_REG_VALUE, &value,
              PTMP_STEPS_REG_HITS, &hits));
    SF_LOGI("ptm", "total=%u left=%u rounds=%u value=%u hits=%u", (unsigned)total, (unsigned)left,
            (unsigned)rounds, (unsigned)value, (unsigned)hits);
    CHECK(total == 130 && left == 0 && rounds == 5 && value == 899780 && hits == 6);
    return true;
}

/* A program that runs from SRAM and has no end. */
static bool run_from_sram(void)
{
    static volatile uint32_t table[9] = {
        0x00001000, 0x00002000, 0x0000f000, 0x12340000, 0x0000ffff, 1, 0xabcd8000, 0x00008000,
    };
    sf_ptm_handle_t ptm;
    CHECK(sf_ptm_open(&sf_ptm1, &(sf_ptm_config_t){.core = ptmp_checksum.core}, &ptm) == SF_OK);
    /* The second load takes a running core. */
    for (unsigned i = 0; i < 2; ++i) {
        uint32_t rounds, later;
        table[8] = 0;
        CHECK(sf_ptm_load(ptm, &ptmp_checksum) == SF_OK);
        CHECK(sf_ptm_set_reg(ptm, PTMP_CHECKSUM_REG_TABLE, (uintptr_t)table) == SF_OK);
        CHECK(sf_ptm_start(ptm) == SF_OK);
        sf_sleep_ms(2);
        CHECK(sf_ptm_get_reg(ptm, PTMP_CHECKSUM_REG_ROUNDS, &rounds) == SF_OK);
        sf_sleep_ms(2);
        CHECK(sf_ptm_get_reg(ptm, PTMP_CHECKSUM_REG_ROUNDS, &later) == SF_OK);
        CHECK(table[8] == 0x2000 && rounds != later);
    }
    CHECK(sf_ptm_close(ptm) == SF_OK);
    return true;
}

/* Programs written with the macros of ptm_ins.h. A helper releases the main core, and
 * both start in the same cycle. */
static const uint32_t main_code[] = {
    PTM_SET(PTM_X, PTM_ZERO, OP_ADD, 0x22),
    PTM_WAIT(WAIT_EVT1, 1, 0),
    PTM_WAIT(0, 0, 0),
};
static const uint32_t helper_code[] = {
    PTM_SET(PTM_Y, PTM_Y, OP_ADD, 1),
    PTM_SET(PTM_EVTS, PTM_ZERO, OP_OR, 1 << 1),
};
static const uint32_t fault_code[] = {
    PTM_LDM(PTM_X, 0x5eadbeec), /* No memory. */
    PTM_WAIT(0, 0, 0),
};
#define PROGRAM(array, repeat)                                                                     \
    {                                                                                              \
        .code = array,                                                                             \
        .words = sizeof(array) / sizeof(array[0]),                                                 \
        .core = SF_PTM_CORE_ANY,                                                                   \
        .config = {.rep = repeat, .end0 = sizeof(array) / sizeof(array[0]) - 1},                   \
    }
static const sf_ptm_program_t main_program = PROGRAM(main_code, 0);
static const sf_ptm_program_t helper_program = PROGRAM(helper_code, 255);
static const sf_ptm_program_t fault_program = PROGRAM(fault_code, 0);

static atomic_uint reported;

static void on_event(sf_ptm_handle_t ptm, uint32_t events, void *user)
{
    (void)ptm;
    (void)user;
    atomic_fetch_or(&reported, events);
}

static uint32_t wait_for_event(void)
{
    for (unsigned ms = 0; ms < 100 && !atomic_load(&reported); ++ms) {
        sf_sleep_ms(1);
    }
    return atomic_exchange(&reported, 0);
}

static bool run_two_cores(void)
{
    sf_ptm_handle_t cores[2];
    uint32_t passes;
    CHECK(sf_ptm_open(&sf_ptm1, &(sf_ptm_config_t){.core = 0, .on_event = on_event}, &cores[0]) ==
          SF_OK);
    CHECK(sf_ptm_open(&sf_ptm1, &(sf_ptm_config_t){.core = 1}, &cores[1]) == SF_OK);
    CHECK(sf_ptm_load(cores[0], &main_program) == SF_OK);
    CHECK(sf_ptm_load(cores[1], &helper_program) == SF_OK);
    CHECK(sf_ptm_start_all(cores, 2) == SF_OK);
    CHECK(wait_for_event() == SF_PTM_EVENT);
    CHECK(sf_ptm_stop(cores[1]) == SF_OK);
    CHECK(sf_ptm_get_reg(cores[1], SF_PTM_REG_Y, &passes) == SF_OK && passes);

    /* The core stops at a bus error. Another load clears it. */
    CHECK(sf_ptm_load(cores[0], &fault_program) == SF_OK && sf_ptm_start(cores[0]) == SF_OK);
    CHECK(wait_for_event() == SF_PTM_ERROR);
    sf_ptm_status_t status;
    CHECK(sf_ptm_get_status(cores[0], &status) == SF_OK);
    CHECK(!status.running && status.errors == SF_PTM_ERROR);
    CHECK(sf_ptm_load(cores[0], &main_program) == SF_OK && sf_ptm_start(cores[0]) == SF_OK);
    CHECK(wait_for_event() == SF_PTM_EVENT); /* EVT1 is still set. */
    CHECK(sf_ptm_close(cores[1]) == SF_OK && sf_ptm_close(cores[0]) == SF_OK);
    return true;
}

static const sf_ptm_program_t echo_program = {
    .code = ptma_echo_code,
    .words = PTMA_ECHO_WORDS,
    .core = SF_PTM_CORE_ANY,
    .io = {.ififo_en = 1, .ofifo_en = 1},
};

static bool use_fifos(void)
{
    static uint32_t sent[256], received[256];
    sf_ptm_handle_t ptm;
    uint32_t word;
    CHECK(sf_ptm_open(&sf_ptm1, &(sf_ptm_config_t){.core = 2}, &ptm) == SF_OK);
    CHECK(sf_ptm_load(ptm, &echo_program) == SF_OK && sf_ptm_start(ptm) == SF_OK);
    CHECK(sf_ptm_pop(ptm, &word) == SF_ERR_BUSY);
    CHECK(sf_ptm_push(ptm, 0x12345678) == SF_OK);
    sf_sleep_ms(1);
    CHECK(sf_ptm_pop(ptm, &word) == SF_OK && word == 0x12345679);

    sf_dma_channel_t rx, tx;
    CHECK(sf_dma_acquire(SF_DMA_PTM1_RX0 + 2, &rx) == SF_OK);
    CHECK(sf_dma_acquire(SF_DMA_PTM1_TX0 + 2, &tx) == SF_OK);
    for (unsigned i = 0; i < 256; ++i) {
        sent[i] = i * 0x01010101;
    }
    CHECK(sf_dma_start_rx(rx, received, sizeof(received)) == SF_OK);
    CHECK(sf_dma_start_tx(tx, sent, sizeof(sent)) == SF_OK);
    CHECK(sf_dma_wait(tx) == SF_OK && sf_dma_wait(rx) == SF_OK);
    for (unsigned i = 0; i < 256; ++i) {
        CHECK(received[i] == sent[i] + 1);
    }
    CHECK(sf_dma_release(rx) == SF_OK && sf_dma_release(tx) == SF_OK);

    bool overflow, underflow;
    CHECK(sf_ptm_fifo_errors(ptm, &overflow, &underflow) == SF_OK && !overflow && !underflow);
    CHECK(sf_ptm_close(ptm) == SF_OK);
    return true;
}

int sf_app_main(void)
{
    if (sf_dma_init(app_dma_channels) != SF_OK || !run_programs() || !run_from_sram() ||
        !run_two_cores() || !use_fifos()) {
        return 1;
    }
    SF_LOGI("ptm", "All programs passed");
    return 0;
}
