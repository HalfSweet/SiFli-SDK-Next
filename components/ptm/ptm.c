#include "components/ptm/ptm.h"
#include "components/clock/clock.h"
#include "components/clock/gate.h"
#include "components/power/lock.h"
#include "components/ptm/ptm_ins.h"
#include "components/runtime/semaphore.h"
#include "register.h"

/* The cores fetch instructions from this memory only. */
enum { SRAM_BASE = 0x20000000, SRAM_SIZE = 512 * 1024, MAX_WAIT_MS = 60000 };

struct sf_ptm_controller {
    PTM_TypeDef *regs;
};

struct sf_ptm {
    PTM_CoreRegTypeDef *regs;
    void (*on_event)(sf_ptm_handle_t ptm, uint32_t events, void *user);
    void *user;
    uint32_t icr, ocr; /* Without the status bits that a write clears. */
    uint8_t windows;   /* Bit n is the program memory of core n. 0 while closed. */
    bool loaded, started;
    sf_sem_t wake;
    sf_clock_client_t clock;
};

const sf_ptm_controller_t sf_ptm1 = {hwp_ptm1};
static struct sf_ptm cores[SF_PTM_CORES];

/* CER, ISR and IER keep one bit per core in each of their fields. */
static uint32_t bit(sf_ptm_handle_t ptm, unsigned first)
{
    return 1u << (first + (unsigned)(ptm - cores));
}

static bool is_open(sf_ptm_handle_t ptm)
{
    for (unsigned i = 0; i < SF_PTM_CORES; ++i) {
        if (ptm == &cores[i]) {
            return ptm->windows != 0;
        }
    }
    return false;
}

static unsigned windows_in_use(void)
{
    unsigned used = 0;
    for (unsigned i = 0; i < SF_PTM_CORES; ++i) {
        used |= cores[i].windows;
    }
    return used;
}

/* The first core turns PTM1 on, and the last one turns it off. */
static sf_ptm_handle_t claim(unsigned core)
{
    sf_ptm_handle_t ptm = NULL;
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    const unsigned used = windows_in_use();
    for (unsigned i = 0; i < SF_PTM_CORES && !ptm; ++i) {
        if ((core == i || core == SF_PTM_CORE_ANY) && !(used & (1u << i))) {
            ptm = &cores[i];
            ptm->windows = 1u << i;
        }
    }
    if (ptm && !used) {
        sf_clock_enable(SF_GATE_PTM1);
        sf_clock_reset(SF_GATE_PTM1);
    }
    __set_PRIMASK(mask);
    return ptm;
}

static void unclaim(sf_ptm_handle_t ptm)
{
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    ptm->windows = 0;
    if (!windows_in_use()) {
        sf_clock_disable(SF_GATE_PTM1);
    }
    __set_PRIMASK(mask);
}

static IRQn_Type irq(sf_ptm_handle_t ptm)
{
    return (IRQn_Type)(PTM1_CORE0_IRQn + (ptm - cores));
}

/* EVTn and the error flags of core n share an interrupt line. */
static void set_interrupts(sf_ptm_handle_t ptm, bool event, bool error)
{
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    MODIFY_REG(hwp_ptm1->IER, bit(ptm, PTM_IER_EVTIE0_Pos) | bit(ptm, PTM_IER_ERRIE0_Pos),
               (event ? bit(ptm, PTM_IER_EVTIE0_Pos) : 0) |
                   (error ? bit(ptm, PTM_IER_ERRIE0_Pos) : 0));
    __DSB();
    __set_PRIMASK(mask);
}

/* A reset during an instruction fetch from memory can block such fetches of all cores
 * until PTM1 is reset, so the core stops first. The program memory stays. */
static void stop_and_reset(sf_ptm_handle_t ptm)
{
    WRITE_REG(hwp_ptm1->CER, bit(ptm, PTM_CER_STOP0_Pos));
    (void)READ_REG(hwp_ptm1->CER);
    set_interrupts(ptm, false, false);
    WRITE_REG(hwp_ptm1->CER, bit(ptm, PTM_CER_RST0_Pos));
    WRITE_REG(hwp_ptm1->ISR, bit(ptm, PTM_ISR_EVT0_Pos));
}

sf_err_t sf_ptm_open(const sf_ptm_controller_t *controller, const sf_ptm_config_t *config,
                     sf_ptm_handle_t *out)
{
    if (controller != &sf_ptm1 || !config || !out ||
        (config->core >= SF_PTM_CORES && config->core != SF_PTM_CORE_ANY)) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_ptm_handle_t ptm = claim(config->core);
    if (!ptm) {
        return SF_ERR_BUSY;
    }
    if (!sf_sem_init(&ptm->wake, 0, 1)) {
        unclaim(ptm);
        return SF_ERR_NO_MEM;
    }
    ptm->clock = (sf_clock_client_t){.prepare = sf_clock_refuse};
    sf_err_t err = sf_clock_attach(&ptm->clock);
    if (err != SF_OK) {
        sf_sem_deinit(&ptm->wake);
        unclaim(ptm);
        return err;
    }
    ptm->regs = (PTM_CoreRegTypeDef *)&hwp_ptm1->CCR0 + (ptm - cores);
    ptm->on_event = config->on_event;
    ptm->user = config->user;
    ptm->loaded = false;
    ptm->started = false;
    stop_and_reset(ptm);
    NVIC_ClearPendingIRQ(irq(ptm));
    NVIC_SetPriority(irq(ptm), 5);
    NVIC_EnableIRQ(irq(ptm));
    sf_power_acquire();
    *out = ptm;
    return SF_OK;
}

sf_err_t sf_ptm_close(sf_ptm_handle_t ptm)
{
    if (!is_open(ptm)) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    stop_and_reset(ptm);
    NVIC_DisableIRQ(irq(ptm));
    NVIC_ClearPendingIRQ(irq(ptm));
    sf_clock_detach(&ptm->clock);
    sf_sem_deinit(&ptm->wake);
    unclaim(ptm);
    sf_power_release();
    return SF_OK;
}

static bool valid_program(sf_ptm_handle_t ptm, const sf_ptm_program_t *program)
{
    if (!program || !program->code || !program->words || program->words > SF_PTM_TCM_WORDS ||
        (program->core != SF_PTM_CORE_ANY && program->core != ptm - cores)) {
        return false;
    }
    const uintptr_t offset = (uintptr_t)program->ram - SRAM_BASE;
    const size_t size = program->ram_words * sizeof(uint32_t);
    if (size && (!program->ram_code || offset > SRAM_SIZE - size)) {
        return false;
    }
    for (unsigned i = 0; i < program->patch_count; ++i) {
        if (program->patches[i].address >= program->words ||
            program->patches[i].target >= program->ram_words) {
            return false;
        }
    }
    return true;
}

/* A program longer than one window goes on in the next, and after core 3 in core 0. */
static bool take_windows(sf_ptm_handle_t ptm, unsigned words)
{
    unsigned need = 0;
    for (unsigned word = 0; word < words; word += SF_PTM_CORE_WORDS) {
        need |= 1u << ((ptm - cores + word / SF_PTM_CORE_WORDS) % SF_PTM_CORES);
    }
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    const uint8_t previous = ptm->windows;
    ptm->windows = 0;
    const bool vacant = !(windows_in_use() & need);
    ptm->windows = vacant ? need : previous;
    __set_PRIMASK(mask);
    return vacant;
}

static uint32_t field(uint32_t value, uint32_t position, uint32_t mask)
{
    return (value << position) & mask;
}
#define FIELD(value, name) field(value, name##_Pos, name##_Msk)

sf_err_t sf_ptm_load(sf_ptm_handle_t ptm, const sf_ptm_program_t *program)
{
    if (!is_open(ptm) || !valid_program(ptm, program)) {
        return SF_ERR_INVALID_ARG;
    }
    stop_and_reset(ptm);
    ptm->loaded = false;
    ptm->started = false;
    if (!take_windows(ptm, program->words)) {
        return SF_ERR_BUSY;
    }
    for (unsigned i = 0; i < program->ram_words; ++i) {
        ((volatile uint32_t *)program->ram)[i] = program->ram_code[i];
    }
    __DSB();
    volatile uint32_t *tcm = PTM1_CORE0_TCM;
    const unsigned first = SF_PTM_CORE_WORDS * (unsigned)(ptm - cores);
    for (unsigned i = 0; i < program->words; ++i) {
        uint32_t word = program->code[i];
        for (unsigned n = 0; n < program->patch_count; ++n) {
            const sf_ptm_patch_t *patch = &program->patches[n];
            const uint32_t address = (uintptr_t)&program->ram[patch->target];
            if (patch->address == i) {
                word |= patch->high ? address >> 16 : address & 0xffff;
            }
        }
        tcm[(first + i) % SF_PTM_TCM_WORDS] = word;
    }
    const sf_ptm_core_config_t *config = &program->config;
    const sf_ptm_io_config_t *io = &program->io;
    WRITE_REG(ptm->regs->CCR, FIELD(config->psc, PTM_CCR0_PSC) | FIELD(config->rep, PTM_CCR0_REP) |
                                  FIELD(config->end0, PTM_CCR0_END0) |
                                  FIELD(config->end1, PTM_CCR0_END1));
    ptm->icr = FIELD(io->ififo_en, PTM_ICR0_IFIFO) | FIELD(io->iauto, PTM_ICR0_IAUTO) |
               FIELD(io->ibase, PTM_ICR0_IBASE) | FIELD(io->irsh, PTM_ICR0_IRSH) |
               FIELD(io->iblock, PTM_ICR0_IBLOCK) | FIELD(io->ishift, PTM_ICR0_ISHIFT) |
               FIELD(io->ilimit, PTM_ICR0_ILIMIT);
    ptm->ocr = FIELD(io->ofifo_en, PTM_OCR0_OFIFO) | FIELD(io->oauto, PTM_OCR0_OAUTO) |
               FIELD(io->obase, PTM_OCR0_OBASE) | FIELD(io->orsh, PTM_OCR0_ORSH) |
               FIELD(io->oblock, PTM_OCR0_OBLOCK) | FIELD(io->oshift, PTM_OCR0_OSHIFT) |
               FIELD(io->olimit, PTM_OCR0_OLIMIT);
    WRITE_REG(ptm->regs->ICR, ptm->icr);
    WRITE_REG(ptm->regs->OCR, ptm->ocr);
    ptm->loaded = true;
    return SF_OK;
}

sf_err_t sf_ptm_start_all(const sf_ptm_handle_t *list, size_t count)
{
    if (!list || !count) {
        return SF_ERR_INVALID_ARG;
    }
    uint32_t enable = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!is_open(list[i])) {
            return SF_ERR_INVALID_ARG;
        }
        if (!list[i]->loaded) {
            return SF_ERR_INVALID_STATE;
        }
        enable |= bit(list[i], PTM_CER_EN0_Pos);
    }
    for (size_t i = 0; i < count; ++i) {
        sf_ptm_handle_t ptm = list[i];
        /* The end of an earlier run is not an event of this one. */
        WRITE_REG(hwp_ptm1->ISR, bit(ptm, PTM_ISR_EVT0_Pos));
        const uint32_t mask = __get_PRIMASK();
        __disable_irq();
        SET_BIT(hwp_ptm1->IER, bit(ptm, PTM_IER_EVTAUTO0_Pos));
        __set_PRIMASK(mask);
        set_interrupts(ptm, ptm->on_event, ptm->on_event);
        ptm->started = true;
    }
    __DSB();
    WRITE_REG(hwp_ptm1->CER, enable);
    return SF_OK;
}

sf_err_t sf_ptm_start(sf_ptm_handle_t ptm)
{
    return sf_ptm_start_all(&ptm, 1);
}

sf_err_t sf_ptm_stop(sf_ptm_handle_t ptm)
{
    if (!is_open(ptm)) {
        return SF_ERR_INVALID_ARG;
    }
    WRITE_REG(hwp_ptm1->CER, bit(ptm, PTM_CER_STOP0_Pos));
    (void)READ_REG(hwp_ptm1->CER);
    return SF_OK;
}

static uint32_t errors(sf_ptm_handle_t ptm, uint32_t isr)
{
    return (isr & bit(ptm, PTM_ISR_ERR0_Pos) ? SF_PTM_ERROR : 0) |
           (isr & bit(ptm, PTM_ISR_TCM0_Pos) ? SF_PTM_TCM_CONFLICT : 0);
}

sf_err_t sf_ptm_wait(sf_ptm_handle_t ptm, uint32_t timeout_ms)
{
    if (!is_open(ptm) || timeout_ms > MAX_WAIT_MS) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR() || ptm->on_event || !ptm->started) {
        return SF_ERR_INVALID_STATE;
    }
    /* The interrupt only wakes the task. The flags stay for the task. */
    (void)sf_sem_take(&ptm->wake, 0);
    set_interrupts(ptm, true, true);
    (void)sf_sem_take(&ptm->wake, timeout_ms);
    set_interrupts(ptm, false, false);
    const uint32_t isr = READ_REG(hwp_ptm1->ISR);
    if (errors(ptm, isr)) {
        return SF_ERR_IO;
    }
    if (!(isr & bit(ptm, PTM_ISR_EVT0_Pos))) {
        return SF_ERR_TIMEOUT;
    }
    WRITE_REG(hwp_ptm1->ISR, bit(ptm, PTM_ISR_EVT0_Pos));
    return SF_OK;
}

sf_err_t sf_ptm_get_status(sf_ptm_handle_t ptm, sf_ptm_status_t *status)
{
    if (!is_open(ptm) || !status) {
        return SF_ERR_INVALID_ARG;
    }
    *status = (sf_ptm_status_t){
        .running = READ_REG(hwp_ptm1->CER) & bit(ptm, PTM_CER_EN0_Pos),
        .errors = errors(ptm, READ_REG(hwp_ptm1->ISR)),
        .pc = READ_REG(ptm->regs->PC),
        .output_empty = READ_REG(ptm->regs->OCR) & PTM_OCR0_OEMPTY,
    };
    return SF_OK;
}

static volatile uint32_t *cpu_register(sf_ptm_handle_t ptm, sf_ptm_reg_t reg)
{
    switch (reg) {
    case SF_PTM_REG_X:
        return &ptm->regs->X;
    case SF_PTM_REG_Y:
        return &ptm->regs->Y;
    case SF_PTM_REG_A:
        return &ptm->regs->A;
    case SF_PTM_REG_B:
        return &ptm->regs->B;
    }
    return NULL;
}

static uint32_t width_mask(sf_ptm_reg_t reg)
{
    return reg == SF_PTM_REG_A || reg == SF_PTM_REG_B ? 0xffff : UINT32_MAX;
}

sf_err_t sf_ptm_set_reg(sf_ptm_handle_t ptm, sf_ptm_reg_t reg, uint32_t value)
{
    volatile uint32_t *hw = is_open(ptm) ? cpu_register(ptm, reg) : NULL;
    if (!hw) {
        return SF_ERR_INVALID_ARG;
    }
    *hw = value & width_mask(reg);
    return SF_OK;
}

sf_err_t sf_ptm_get_reg(sf_ptm_handle_t ptm, sf_ptm_reg_t reg, uint32_t *value)
{
    volatile uint32_t *hw = is_open(ptm) ? cpu_register(ptm, reg) : NULL;
    if (!hw || !value) {
        return SF_ERR_INVALID_ARG;
    }
    *value = *hw & width_mask(reg);
    return SF_OK;
}

sf_err_t sf_ptm_push(sf_ptm_handle_t ptm, uint32_t word)
{
    if (!is_open(ptm)) {
        return SF_ERR_INVALID_ARG;
    }
    if (!ptm->started) {
        return SF_ERR_INVALID_STATE;
    }
    if (READ_REG(ptm->regs->OCR) & PTM_OCR0_OFULL) {
        return SF_ERR_BUSY;
    }
    WRITE_REG(ptm->regs->OFIFO, word);
    return SF_OK;
}

sf_err_t sf_ptm_pop(sf_ptm_handle_t ptm, uint32_t *word)
{
    if (!is_open(ptm) || !word) {
        return SF_ERR_INVALID_ARG;
    }
    if (!ptm->started) {
        return SF_ERR_INVALID_STATE;
    }
    if (READ_REG(ptm->regs->ICR) & PTM_ICR0_IEMPTY) {
        return SF_ERR_BUSY;
    }
    *word = READ_REG(ptm->regs->IFIFO);
    return SF_OK;
}

sf_err_t sf_ptm_fifo_errors(sf_ptm_handle_t ptm, bool *input_overflow, bool *output_underflow)
{
    if (!is_open(ptm) || !input_overflow || !output_underflow) {
        return SF_ERR_INVALID_ARG;
    }
    *input_overflow = READ_REG(ptm->regs->ICR) & PTM_ICR0_IOF;
    *output_underflow = READ_REG(ptm->regs->OCR) & PTM_OCR0_OUF;
    if (*input_overflow) {
        WRITE_REG(ptm->regs->ICR, ptm->icr | PTM_ICR0_IOF);
    }
    if (*output_underflow) {
        WRITE_REG(ptm->regs->OCR, ptm->ocr | PTM_OCR0_OUF);
    }
    return SF_OK;
}

sf_err_t sf_ptm_set_output(sf_ptm_handle_t ptm, uint16_t channels, uint16_t levels)
{
    if (!is_open(ptm)) {
        return SF_ERR_INVALID_ARG;
    }
    WRITE_REG(hwp_ptm1->DOSR, channels & levels);
    WRITE_REG(hwp_ptm1->DOCR, channels & ~levels);
    return SF_OK;
}

sf_err_t sf_ptm_enable_output(sf_ptm_handle_t ptm, uint16_t channels, bool enable)
{
    if (!is_open(ptm)) {
        return SF_ERR_INVALID_ARG;
    }
    WRITE_REG(*(enable ? &hwp_ptm1->DOESR : &hwp_ptm1->DOECR), channels);
    return SF_OK;
}

sf_err_t sf_ptm_get_events(sf_ptm_handle_t ptm, uint16_t *events)
{
    if (!is_open(ptm) || !events) {
        return SF_ERR_INVALID_ARG;
    }
    *events = (uint16_t)READ_REG(hwp_ptm1->ISR);
    return SF_OK;
}

sf_err_t sf_ptm_clear_events(sf_ptm_handle_t ptm, uint16_t events)
{
    if (!is_open(ptm)) {
        return SF_ERR_INVALID_ARG;
    }
    WRITE_REG(hwp_ptm1->ISR, events);
    return SF_OK;
}

static void handle(sf_ptm_handle_t ptm)
{
    if (!ptm->on_event) {
        set_interrupts(ptm, false, false);
        (void)sf_sem_give(&ptm->wake);
        return;
    }
    const uint32_t isr = READ_REG(hwp_ptm1->ISR);
    uint32_t events = errors(ptm, isr);
    if (events) {
        /* Only a reset of the core clears these flags. */
        set_interrupts(ptm, true, false);
    }
    if (isr & bit(ptm, PTM_ISR_EVT0_Pos)) {
        WRITE_REG(hwp_ptm1->ISR, bit(ptm, PTM_ISR_EVT0_Pos));
        __DSB();
        events |= SF_PTM_EVENT;
    }
    if (events) {
        ptm->on_event(ptm, events, ptm->user);
    }
}

void PTM1_CORE0_IRQHandler(void)
{
    handle(&cores[0]);
}

void PTM1_CORE1_IRQHandler(void)
{
    handle(&cores[1]);
}

void PTM1_CORE2_IRQHandler(void)
{
    handle(&cores[2]);
}

void PTM1_CORE3_IRQHandler(void)
{
    handle(&cores[3]);
}
