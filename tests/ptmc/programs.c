/* Programs written by hand with the macros of ptm_ins.h, which the compiler has to match word
 * for word. ptmc_corpus.py holds their kernel IR and settings. The sources are drv_dcmi.c, the
 * PTM examples and the PTM guide of SiFli-SDK 4188917054. regen_golden.py compiles the arrays. */
#include "components/ptm/ptm_ins.h"

/* An 8 bit camera: pixel clock on IN8, HSYNC on IN9, VSYNC on IN10. */
static const uint32_t dvp[] = {
    PTM_SET(PTM_Y, PTM_ZERO, OP_ADD, 0),
    PTM_WAIT(WAIT_IN10, 1, 0),
    PTM_WAIT(WAIT_IN10, 0, 0),
    PTM_WAIT(WAIT_IN8, 0, 0),
    PTM_WAIT(WAIT_IN8, 1, 0),
    PTM_JMP(4, PTM_IN10, JMP_EQCH, PTM_ALL1, 0),
    PTM_JMP(-3, PTM_IN9, JMP_EQCH, PTM_ZERO, 0),
    PTM_IO(IO_PULL8, IO_NOP, IO_NOP, 0),
    PTM_JMP(-5, PTM_ZERO, JMP_EQ, PTM_ZERO, 0),
    PTM_SET(PTM_X, PTM_X, OP_ADD, 1),
};

static const uint32_t straight[] = {
    PTM_SET(PTM_X, PTM_ZERO, OP_ADD, 0x1234U),
    PTM_SET(PTM_Y, PTM_X, OP_ADD, 1U),
};

static const uint32_t counting[] = {
    PTM_SET(PTM_B, PTM_ZERO, OP_ADD, 5U),
    PTM_SET(PTM_X, PTM_X, OP_ADD, 3U),
    PTM_JMP(-1, PTM_B, JMP_NEQDEC, PTM_ZERO, 0),
    PTM_WAIT(0, 0, 0),
};

static const uint32_t delay[] = {
    PTM_WAIT(0, 0, 100),
    PTM_JMP(-1, PTM_ZERO, JMP_EQ, PTM_ZERO, 0),
};

static const uint32_t sample[] = {
    PTM_IO(IO_PULL8, IO_NOP, IO_NOP, 0),
    PTM_WAIT(0, 0, 0),
};

/* The master waits for EVT1, which the helper sets. */
static const uint32_t master[] = {
    PTM_SET(PTM_X, PTM_ZERO, OP_ADD, 0x22U),
    PTM_WAIT(WAIT_EVT1, 1, 0),
    PTM_WAIT(0, 0, 0),
};

static const uint32_t helper[] = {
    PTM_SET(PTM_EVTS, PTM_ZERO, OP_OR, (1U << 1)),
    PTM_SET(PTM_X, PTM_ZERO, OP_ADD, 1U),
    PTM_SET(PTM_Y, PTM_Y, OP_ADD, 1U),
};

/* A load from an address without memory. The macro drops the bits it cannot hold. */
static const uint32_t fault[] = {
    PTM_LDM(PTM_X, 0xDEADBEEFU),
    PTM_WAIT(0, 0, 0),
};

static const uint32_t recovery[] = {
    PTM_SET(PTM_X, PTM_ZERO, OP_ADD, 0x22U),
    PTM_WAIT(0, 0, 0),
};

static const uint32_t endless[] = {
    PTM_SET(PTM_X, PTM_ZERO, OP_ADD, 0),
    PTM_SET(PTM_X, PTM_X, OP_ADD, 1),
    PTM_JMP(-1, PTM_ZERO, JMP_EQ, PTM_ZERO, 0),
};
