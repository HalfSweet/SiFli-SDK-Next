# Programmable I/O with PTM1

The Parallel Task Machine of the SF32LB57 HCPU has four small cores that run beside the CPU. A core sets and samples pins, waits for edges and hardware triggers, reads and writes memory and moves FIFO words. Instructions in its program memory take a known number of cycles. Use it for a custom bus, a camera port, a pulse train or an acquisition loop. Link [`//components/ptm`](../components/ptm/ptm.h) to run programs.

| Resource | Amount |
| --- | --- |
| Cores | 4, at HCLK or a divided rate |
| Program memory | 16 words per core. Longer programs run from SRAM |
| Registers | `X` and `Y` with 32 bits, `A` and `B` with 16 bits |
| FIFOs | One in each direction per core, 8 words deep, or 4 each when a program uses both |
| Channels | 16, shared by the cores. Each one goes to any PA pad through [Pinmux](pinmux.md) |
| Events | 16 flags, shared by the cores. `EVT0` to `EVT3` interrupt the CPU for core 0 to 3 |

## Write a program

| Source | Use |
| --- | --- |
| [`.ptm`](ptm-language.md) | The PTM language. The compiler `ptmc` assigns registers, derives the core and FIFO settings and checks timing assertions |
| [`.pasm`](ptm-assembler.md) | One instruction per line with labels. The caller supplies the settings |
| [`ptm_ins.h`](../components/ptm/ptm_ins.h) | C macros that give instruction words |

List `.ptm` and `.pasm` files in a `ptm_library` and depend on it like on any C library.

```starlark
load("@sifli_sdk//components/ptm:defs.bzl", "ptm_library")

ptm_library(
    name = "programs",
    srcs = [
        "count.ptm",
        "echo.pasm",
    ],
)
```

The build compiles each file and stops at an error with its source line. `count.ptm` gives the header `count.ptm.h` and the listing `count.ptm.lst`, which shows every instruction with its cycle counts. Build the listing alone with `bazel build //path:count.ptm.lst`, or use [`sdk.py ptm`](ptm-language.md#check-and-compile) outside a build.

List the controller in the image's [`peripherals`](build-and-configuration.md#controllers-opened-in-c).

```yaml
images:
  app:
    peripherals: [ptm1]
```

## Run a program

[`count.ptm`](../examples/sf32lb57_lcd_ptm/count.ptm) adds to its variable `total` and ends. A `.ptm` file gives a constant program `ptmp_<instance>` and names its core and registers.

```c
#include "count.ptm.h"

sf_err_t count_from(uint32_t start, uint32_t *total)
{
    sf_ptm_handle_t ptm;
    const sf_ptm_config_t config = {.core = PTMP_COUNT_CORE};
    sf_err_t err = sf_ptm_open(&sf_ptm1, &config, &ptm);
    if (err != SF_OK) {
        return err;
    }
    err = sf_ptm_load(ptm, &ptmp_count);
    if (err == SF_OK) {
        err = sf_ptm_set_reg(ptm, PTMP_COUNT_REG_TOTAL, start);
    }
    if (err == SF_OK) {
        err = sf_ptm_start(ptm);
    }
    if (err == SF_OK) {
        err = sf_ptm_wait(ptm, 100);
    }
    if (err == SF_OK) {
        err = sf_ptm_get_reg(ptm, PTMP_COUNT_REG_TOTAL, total);
    }
    sf_err_t closed = sf_ptm_close(ptm);
    return err == SF_OK ? closed : err;
}
```

1. `sf_ptm_open` claims one core, or any vacant one for `SF_PTM_CORE_ANY`. It returns `SF_ERR_BUSY` when the core is taken. The first open core turns PTM1 on.
2. `sf_ptm_load` stops the core, clears its registers, FIFOs and errors and copies the program. Load again for another run.
3. `sf_ptm_set_reg` sets entry values. The load clears the registers, so call it in between.
4. `sf_ptm_start` runs the program. `sf_ptm_stop` pauses it, and another start goes on from there.
5. `sf_ptm_close` stops the core. The channels keep their levels until the last core is closed.

Open, close and wait run in task context. The other calls work in any context. One owner uses a handle at a time. HCLK [cannot change](clock.md#what-the-drivers-do) and the chip stays out of [light sleep](power.md) while a core is open.

### Programs from words

For a `.pasm` file or an array of macros, fill in the program yourself.

```c
#include "echo.pasm.h"

static const sf_ptm_program_t echo = {
    .code = ptma_echo_code,
    .words = PTMA_ECHO_WORDS,
    .core = SF_PTM_CORE_ANY,
    .config = {.rep = 0, .end0 = 0},
    .io = {.ififo_en = 1, .ofifo_en = 1},
};
```

A pass ends after the word at address `end0` or `end1`, and address 0 is no end. `rep` counts the passes after the first one, and 255 repeats forever. A program without an end needs its own jump. `psc` divides the clock of the core by `psc + 1`.

## Events and errors

With `on_event`, the core interrupts the CPU at priority 5. Without it, `sf_ptm_wait` puts the task to sleep until one of the following happens.

| Event | `sf_ptm_wait` | Cause |
| --- | --- | --- |
| `SF_PTM_EVENT` | `SF_OK` | The last pass ended, or the program set the event with the number of its core |
| `SF_PTM_ERROR` | `SF_ERR_IO` | An access to an address without memory, or an illegal instruction. The core stops |
| `SF_PTM_TCM_CONFLICT` | `SF_ERR_IO` | Two cores reached the same program memory |

A load clears an error. `sf_ptm_get_status` shows the errors, the program counter and whether the core runs. `sf_ptm_get_events` and `sf_ptm_clear_events` reach all 16 flags, which programs also use to wait for each other.

## Several cores

`sf_ptm_start_all` starts several cores in the same HCLK cycle.

```c
const sf_ptm_handle_t cores[] = {master, helper};
err = sf_ptm_start_all(cores, 2);
```

Give each program its own channels and events. A handwritten program longer than 16 words also takes the program memory of the next cores. A load returns `SF_ERR_BUSY` when one of them is open.

## FIFOs and DMA

Samples from the channels reach the CPU through the input FIFO, and the output FIFO feeds the channels. `sf_ptm_push` and `sf_ptm_pop` move one word and return `SF_ERR_BUSY` when the FIFO is full or empty. A core accepts words from its first start on. `sf_ptm_fifo_errors` tells whether a FIFO lost a word.

For streams, use the [DMA pool](drivers.md#use-a-lease). Add the number of the core to `SF_DMA_PTM1_RX0` for its input FIFO and to `SF_DMA_PTM1_TX0` for its output FIFO. These transfers move 32-bit words, so buffers and sizes are multiples of four bytes.

```c
sf_dma_channel_t rx;
err = sf_dma_acquire(SF_DMA_PTM1_RX0 + 1, &rx); /* Core 1. */
if (err == SF_OK) {
    err = sf_dma_rx_async(rx, samples, sizeof(samples), true, on_samples, NULL);
}
```

## Pins

Connect each channel to a pad before the program needs it, for example with `sf_pin_connect(SF_PA24, SF_PTM1_CH0)`. A program enables the output of a channel when it first drives it. To set a level before that, call `sf_ptm_set_output` and then `sf_ptm_enable_output`.

## Example

[`sf32lb57_lcd_ptm`](../examples/sf32lb57_lcd_ptm/) needs no wiring. It runs four `.ptm` programs, one of them from SRAM, starts two cores together, recovers from a bus error and sends words through the FIFOs of a core with the CPU and DMA.

```sh
sdk.py run sf32lb57_lcd_ptm --mode sram --port DEVICE
```
