#include "components/clock/clock.h"
#include "components/cmsis/cm33.h"
#include "components/coremark/benchmark.h"
#include "components/log/log.h"
#include "components/memory/memory.h"
#include "components/psram/psram.h"
#include "components/runtime/api.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern const uint32_t sf_coremark_iterations;

static void dwt_enable(void)
{
    DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
    __DSB();
    __ISB();
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    __DSB();
    __ISB();
}

static uint32_t dwt_cycles(void)
{
    return DWT->CYCCNT;
}

static void wait_ms_busy(uint32_t ms, uint32_t hclk_hz)
{
    uint32_t loops = (hclk_hz / 4000u) * ms;
    while (loops--) {
        __NOP();
    }
}

static uint32_t mbps_tenths(uint64_t bytes, uint32_t cycles, uint32_t hclk_hz)
{
    if (!cycles) {
        return 0;
    }
    /* (bytes / 1e6) / (cycles / hclk_hz) * 10 = bytes * hclk_hz / (cycles * 100000). */
    return (uint32_t)((bytes * (uint64_t)hclk_hz) / ((uint64_t)cycles * 100000ULL));
}

static bool bench_psram_bank(const char *label, void *buf, size_t bytes, uint32_t hclk_hz)
{
    uint32_t *words = buf;
    const size_t count = bytes / sizeof(uint32_t);
    const uint32_t seed = 0x5A3C96A5u;
    char line[128];

    uint32_t t0 = dwt_cycles();
    for (size_t i = 0; i < count; ++i) {
        words[i] = seed ^ (uint32_t)(i * 0x9E3779B1u);
    }
    __DSB();
    uint32_t wr_cyc = dwt_cycles() - t0;

    uint32_t acc = 0;
    t0 = dwt_cycles();
    for (size_t i = 0; i < count; ++i) {
        uint32_t v = words[i];
        if (v != (seed ^ (uint32_t)(i * 0x9E3779B1u))) {
            snprintf(line, sizeof(line), "PSRAM %s VERIFY FAIL at word %u\n", label, (unsigned)i);
            sf_log_write(line);
            return false;
        }
        acc ^= v;
    }
    uint32_t rd_cyc = dwt_cycles() - t0;
    (void)acc;

    uint32_t wr_x10 = mbps_tenths(bytes, wr_cyc, hclk_hz);
    uint32_t rd_x10 = mbps_tenths(bytes, rd_cyc, hclk_hz);
    snprintf(line, sizeof(line), "PSRAM %-8s (%u KiB): write %u.%u MB/s | read %u.%u MB/s\n", label,
             (unsigned)(bytes / 1024u), (unsigned)(wr_x10 / 10u), (unsigned)(wr_x10 % 10u),
             (unsigned)(rd_x10 / 10u), (unsigned)(rd_x10 % 10u));
    sf_log_write(line);
    return true;
}

static bool bench_psram_burst(const char *label, void *buf, size_t bytes, uint32_t hclk_hz)
{
    uint32_t *w = buf;
    const size_t count = bytes / sizeof(uint32_t);
    char line[128];

    uint32_t t0 = dwt_cycles();
    for (size_t i = 0; i < count; i += 8) {
        w[i + 0] = 0x11111111u;
        w[i + 1] = 0x22222222u;
        w[i + 2] = 0x33333333u;
        w[i + 3] = 0x44444444u;
        w[i + 4] = 0x55555555u;
        w[i + 5] = 0x66666666u;
        w[i + 6] = 0x77777777u;
        w[i + 7] = 0x88888888u;
    }
    __DSB();
    uint32_t wr_cyc = dwt_cycles() - t0;

    uint32_t acc = 0;
    t0 = dwt_cycles();
    for (size_t i = 0; i < count; i += 8) {
        acc ^=
            w[i + 0] ^ w[i + 1] ^ w[i + 2] ^ w[i + 3] ^ w[i + 4] ^ w[i + 5] ^ w[i + 6] ^ w[i + 7];
    }
    uint32_t rd_cyc = dwt_cycles() - t0;
    if (acc != 0u) {
        return false;
    }

    uint32_t wr_x10 = mbps_tenths(bytes, wr_cyc, hclk_hz);
    uint32_t rd_x10 = mbps_tenths(bytes, rd_cyc, hclk_hz);
    snprintf(line, sizeof(line), "PSRAM %-8s burst (%u KiB): write %u.%u MB/s | read %u.%u MB/s\n",
             label, (unsigned)(bytes / 1024u), (unsigned)(wr_x10 / 10u), (unsigned)(wr_x10 % 10u),
             (unsigned)(rd_x10 / 10u), (unsigned)(rd_x10 % 10u));
    sf_log_write(line);
    return true;
}

static bool run_psram_benchmarks(uint32_t hclk_hz)
{
    char line[128];
    const sf_psram_info_t *p1 = sf_psram_info("primary");
    const sf_psram_info_t *p2 = sf_psram_info("secondary");
    if (!p1 || !p2) {
        sf_log_write("PSRAM lookup failed\n");
        return false;
    }
    snprintf(line, sizeof(line),
             "PSRAM MPI1: base=0x%08x size=%u MiB id=0x%04x @ %u MHz\n"
             "PSRAM MPI2: base=0x%08x size=%u MiB id=0x%04x @ %u MHz\n",
             (unsigned)p1->base, (unsigned)(p1->size >> 20), (unsigned)p1->id,
             (unsigned)(p1->clock_hz / 1000000u), (unsigned)p2->base, (unsigned)(p2->size >> 20),
             (unsigned)p2->id, (unsigned)(p2->clock_hz / 1000000u));
    sf_log_write(line);

    enum { BENCH_BYTES = 2u * 1024u * 1024u };
    void *b1 = sf_malloc_from("wb1", BENCH_BYTES);
    void *b2 = sf_malloc_from("wb2", BENCH_BYTES);
    void *dma = sf_malloc_dma(BENCH_BYTES, SF_MEM_EXTERNAL, SF_MEM_MASTER_DMAC1);
    if (!b1 || !b2 || !dma) {
        sf_log_write("PSRAM benchmark allocation failed\n");
        sf_free(b1);
        sf_free(b2);
        sf_free(dma);
        return false;
    }

    bool ok = bench_psram_bank("MPI1-WB", b1, BENCH_BYTES, hclk_hz) &&
              bench_psram_bank("MPI2-WB", b2, BENCH_BYTES, hclk_hz) &&
              bench_psram_bank("MPI1-NC", dma, BENCH_BYTES, hclk_hz) &&
              bench_psram_burst("MPI1-WB", b1, BENCH_BYTES, hclk_hz) &&
              bench_psram_burst("MPI2-WB", b2, BENCH_BYTES, hclk_hz) &&
              bench_psram_burst("MPI1-NC", dma, BENCH_BYTES, hclk_hz);

    if (ok) {
        uint32_t t0 = dwt_cycles();
        memcpy(b2, b1, BENCH_BYTES);
        __DSB();
        uint32_t cp_cyc = dwt_cycles() - t0;
        if (memcmp(b1, b2, BENCH_BYTES) != 0) {
            sf_log_write("PSRAM cross-bank memcpy verify FAILED\n");
            ok = false;
        } else {
            uint32_t cp_x10 = mbps_tenths(BENCH_BYTES, cp_cyc, hclk_hz);
            snprintf(line, sizeof(line), "PSRAM MPI1->MPI2 memcpy (%u KiB): %u.%u MB/s\n",
                     (unsigned)(BENCH_BYTES / 1024u), (unsigned)(cp_x10 / 10u),
                     (unsigned)(cp_x10 % 10u));
            sf_log_write(line);
        }
    }

    sf_free(dma);
    sf_free(b2);
    sf_free(b1);
    return ok;
}

int sf_app_main(void)
{
    if (sf_clock_set_hclk(240000000) != SF_OK) {
        sf_log_write("clock 240 MHz failed\n");
        return 1;
    }
    uint32_t hclk = sf_clock_get_hz(SF_CLOCK_HCLK);
    uint32_t pclk1 = sf_clock_get_hz(SF_CLOCK_PCLK1);
    uint32_t pclk2 = sf_clock_get_hz(SF_CLOCK_PCLK2);
    char line[96];
    snprintf(line, sizeof(line), "Clock: HCLK=%u MHz PCLK1=%u MHz PCLK2=%u.%u MHz\n",
             (unsigned)(hclk / 1000000u), (unsigned)(pclk1 / 1000000u),
             (unsigned)(pclk2 / 1000000u), (unsigned)((pclk2 % 1000000u) / 100000u));
    sf_log_write(line);

    /* Let an attached J-Link finish detaching before arming DEMCR.TRCENA. */
    wait_ms_busy(150, hclk);
    dwt_enable();
    if (!run_psram_benchmarks(hclk)) {
        return 2;
    }
    return sf_coremark_run(sf_coremark_iterations) ? 0 : 3;
}
