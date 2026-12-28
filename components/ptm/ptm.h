#ifndef SF_PTM_H
#define SF_PTM_H

#include "components/driver/error.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The Parallel Task Machine runs small programs on four cores that drive and
 * sample sixteen channels, move words and wait for hardware triggers. */
typedef struct sf_ptm_controller sf_ptm_controller_t;
extern const sf_ptm_controller_t sf_ptm1;
typedef struct sf_ptm *sf_ptm_handle_t; /* One core. */

enum {
    SF_PTM_CORES = 4,
    SF_PTM_CORE_ANY = 0xff,
    SF_PTM_CORE_WORDS = 16, /* Program memory window of one core. */
    SF_PTM_TCM_WORDS = SF_PTM_CORES * SF_PTM_CORE_WORDS,
};

typedef struct {
    uint8_t psc;  /* The core runs at HCLK / (psc + 1). */
    uint8_t rep;  /* Passes after the first one. 255 never ends. */
    uint8_t end0; /* A pass ends after the word at this address. 0 is no end. */
    uint8_t end1; /* A second end address. */
} sf_ptm_core_config_t;

/* Channels -> Y -> input FIFO, and output FIFO -> X -> channels. */
typedef struct {
    uint8_t ififo_en; /* Use the input FIFO. */
    uint8_t iauto;    /* Push Y after ilimit bits. */
    uint8_t ibase;    /* Input n is channel (n + ibase) % 16. */
    uint8_t irsh;     /* Shift in to the right, otherwise to the left. */
    uint8_t iblock;   /* Wait while the FIFO is full. */
    uint8_t ishift;   /* Extra shift ahead of a push. */
    uint8_t ilimit;   /* 1..31, and 0 for 32. */
    uint8_t ofifo_en; /* Use the output FIFO. */
    uint8_t oauto;    /* Pop into X after olimit bits. */
    uint8_t obase;    /* Output n is channel (n + obase) % 16. */
    uint8_t orsh;     /* Shift out to the right, otherwise to the left. */
    uint8_t oblock;   /* Wait while the FIFO is empty. */
    uint8_t oshift;   /* Extra shift after a pop. */
    uint8_t olimit;   /* 1..31, and 0 for 32. */
} sf_ptm_io_config_t;

/* Adds half of the address of a word of the RAM buffer to a word of the TCM. */
typedef struct {
    uint8_t address; /* Word of code. */
    uint8_t high;    /* 1 for bits 31..16, 0 for bits 15..0. */
    uint16_t target; /* Word of ram. */
} sf_ptm_patch_t;

/* A program with its configuration. ptmc generates one from a .ptm file. For words
 * from ptm_ins.h or a .pasm file, set code, words, core, config and io. */
typedef struct {
    const uint32_t *code; /* Loaded to address 0 of the core. */
    uint8_t words;        /* 1..64. More than 16 also take the windows of the next cores. */
    uint8_t core;         /* The only core that can run it, or SF_PTM_CORE_ANY. */
    sf_ptm_core_config_t config;
    sf_ptm_io_config_t io;
    /* The part that runs from memory, if any. ram is written by each load and has to
     * be in the SRAM of the HCPU. */
    uint32_t *ram;
    const uint32_t *ram_code;
    const sf_ptm_patch_t *patches;
    uint16_t ram_words;
    uint8_t patch_count;
} sf_ptm_program_t;

enum {
    SF_PTM_EVENT = 1u << 0,        /* The program ended or set EVTn, n being the core. */
    SF_PTM_ERROR = 1u << 1,        /* Bus error or illegal instruction. The core stopped. */
    SF_PTM_TCM_CONFLICT = 1u << 2, /* Two cores reached the same program memory. */
};

typedef struct {
    uint8_t core; /* 0..3 or SF_PTM_CORE_ANY. */
    /* Optional, IRQ priority 5. Without it the core interrupts nothing, and
     * sf_ptm_wait reports events. */
    void (*on_event)(sf_ptm_handle_t ptm, uint32_t events, void *user);
    void *user;
} sf_ptm_config_t;

/* Task context. Open claims a core that is stopped and has no program. HCLK cannot
 * change while a core is open. Close stops the core and gives it back. The channels
 * keep their level until the last core is closed. */
sf_err_t sf_ptm_open(const sf_ptm_controller_t *controller, const sf_ptm_config_t *config,
                     sf_ptm_handle_t *out);
sf_err_t sf_ptm_close(sf_ptm_handle_t ptm);

/* The calls below work in any context. One owner uses a handle at a time, and
 * different cores are independent. */

/* Stop the core, clear its registers, FIFOs and errors, and load a program. It keeps
 * no pointer to the program except to its RAM buffer. SF_ERR_BUSY when a long program
 * reaches the window of an open core. */
sf_err_t sf_ptm_load(sf_ptm_handle_t ptm, const sf_ptm_program_t *program);
/* Run the loaded program from its first word, or go on after sf_ptm_stop. Load a
 * program again to run it another time or after an error. */
sf_err_t sf_ptm_start(sf_ptm_handle_t ptm);
/* The same for several cores in one HCLK cycle. */
sf_err_t sf_ptm_start_all(const sf_ptm_handle_t *cores, size_t count);
sf_err_t sf_ptm_stop(sf_ptm_handle_t ptm);

/* Task context, 0..60000 ms, for a core without on_event. Sleep until the program
 * ends or sets EVTn, and consume that event. SF_ERR_IO after an error. */
sf_err_t sf_ptm_wait(sf_ptm_handle_t ptm, uint32_t timeout_ms);

typedef struct {
    bool running;
    uint32_t errors; /* SF_PTM_ERROR and SF_PTM_TCM_CONFLICT, until the next load. */
    uint32_t pc;
    bool output_empty; /* The output FIFO holds no word. */
} sf_ptm_status_t;
sf_err_t sf_ptm_get_status(sf_ptm_handle_t ptm, sf_ptm_status_t *status);

/* X and Y have 32 bits, A and B 16 bits. Set them after the load. */
typedef enum { SF_PTM_REG_X, SF_PTM_REG_Y, SF_PTM_REG_A, SF_PTM_REG_B } sf_ptm_reg_t;
sf_err_t sf_ptm_set_reg(sf_ptm_handle_t ptm, sf_ptm_reg_t reg, uint32_t value);
sf_err_t sf_ptm_get_reg(sf_ptm_handle_t ptm, sf_ptm_reg_t reg, uint32_t *value);

/* The FIFOs hold 8 words, or 4 each when a program uses both. The core takes words
 * from its first start on, also while it is stopped. SF_ERR_BUSY when the output FIFO
 * is full or the input FIFO is empty. For DMA see SF_DMA_PTM1_TX0 and _RX0. */
sf_err_t sf_ptm_push(sf_ptm_handle_t ptm, uint32_t word);
sf_err_t sf_ptm_pop(sf_ptm_handle_t ptm, uint32_t *word);
/* Whether a FIFO lost a word since the last call. */
sf_err_t sf_ptm_fifo_errors(sf_ptm_handle_t ptm, bool *input_overflow, bool *output_underflow);

/* Channels and EVT0..EVT15 are shared by the cores, bit n for number n. A program
 * enables the output of a channel when it first drives it. */
sf_err_t sf_ptm_set_output(sf_ptm_handle_t ptm, uint16_t channels, uint16_t levels);
sf_err_t sf_ptm_enable_output(sf_ptm_handle_t ptm, uint16_t channels, bool enable);
sf_err_t sf_ptm_get_events(sf_ptm_handle_t ptm, uint16_t *events);
sf_err_t sf_ptm_clear_events(sf_ptm_handle_t ptm, uint16_t events);

#ifdef __cplusplus
}
#endif
#endif
