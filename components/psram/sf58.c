/* Dual-bank x16 HPI/OPI PSRAM driver for SF32LB58x packages (MPI1 and MPI2).
 * Timing, mode registers, and SiP pad assignments follow SiFli-SDK
 * bf0_hal_mpi_psram.c and sf32lb58-core_base/bsp_pinmux.c. */
#include "port.h"
#include "sf58.h"
#include "components/clock/chip.h"
#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "components/pinmux/pinmux.h"
#include "ll_mpi.h"

enum {
    HCLK_MIN_HZ = 240000000u,
    HZ_144M = 144000000u,
    HZ_168M = 168000000u,
    SIZE_16M = 0x1000000,
    SIZE_32M = 0x2000000,
    READ_ARRAY = 0x00,
    READ_MODE = 0x40,
    WRITE_ARRAY = 0x80,
    WRITE_MODE = 0xc0,
    RESET = 0xff,
    MR8 = 0x43, /* x16 IO mode (bit 6) + 2 KiB wrap burst (bits 1:0 = 3). */
};

static inline __attribute__((always_inline)) bool route(sf_pad_t pad, sf_signal_t signal,
                                                        sf_pin_pull_t pull)
{
    const sf_pin_config_t pin = {
        .signal = signal,
        .pull = pull,
        .input = SF_INPUT_ENABLE,
        .drive = SF_DRIVE_1,
    };
    return sf_pin_configure(pad, &pin) == SF_OK;
}

static bool route_mpi1_pads(void)
{
    return route(SF_SA00, SF_MPI1_DIO0, SF_PULL_DOWN) &&
           route(SF_SA01, SF_MPI1_DIO1, SF_PULL_DOWN) &&
           route(SF_SA02, SF_MPI1_DIO2, SF_PULL_DOWN) &&
           route(SF_SA03, SF_MPI1_DIO3, SF_PULL_DOWN) &&
           route(SF_SA04, SF_MPI1_DIO4, SF_PULL_DOWN) &&
           route(SF_SA05, SF_MPI1_DIO5, SF_PULL_DOWN) &&
           route(SF_SA06, SF_MPI1_DIO6, SF_PULL_DOWN) &&
           route(SF_SA07, SF_MPI1_DIO7, SF_PULL_DOWN) &&
           route(SF_SA08, SF_MPI1_DQS0, SF_PULL_DOWN) &&
           route(SF_SA09, SF_MPI1_CLK, SF_PULL_NONE) && route(SF_SA10, SF_MPI1_CS, SF_PULL_NONE) &&
           route(SF_SA11, SF_MPI1_DIO8, SF_PULL_DOWN) &&
           route(SF_SA12, SF_MPI1_DIO9, SF_PULL_DOWN) &&
           route(SF_SA13, SF_MPI1_DIO10, SF_PULL_DOWN) &&
           route(SF_SA14, SF_MPI1_DIO11, SF_PULL_DOWN) &&
           route(SF_SA15, SF_MPI1_DIO12, SF_PULL_DOWN) &&
           route(SF_SA16, SF_MPI1_DIO13, SF_PULL_DOWN) &&
           route(SF_SA17, SF_MPI1_DIO14, SF_PULL_DOWN) &&
           route(SF_SA18, SF_MPI1_DIO15, SF_PULL_DOWN) &&
           route(SF_SA19, SF_MPI1_DQS1, SF_PULL_DOWN);
}

static bool route_mpi2_pads(void)
{
    return route(SF_SB00, SF_MPI2_DIO0, SF_PULL_DOWN) &&
           route(SF_SB01, SF_MPI2_DIO1, SF_PULL_DOWN) &&
           route(SF_SB02, SF_MPI2_DIO2, SF_PULL_DOWN) &&
           route(SF_SB03, SF_MPI2_DIO3, SF_PULL_DOWN) &&
           route(SF_SB04, SF_MPI2_DIO4, SF_PULL_DOWN) &&
           route(SF_SB05, SF_MPI2_DIO5, SF_PULL_DOWN) &&
           route(SF_SB06, SF_MPI2_DIO6, SF_PULL_DOWN) &&
           route(SF_SB07, SF_MPI2_DIO7, SF_PULL_DOWN) &&
           route(SF_SB08, SF_MPI2_DQS0, SF_PULL_DOWN) &&
           route(SF_SB09, SF_MPI2_CLK, SF_PULL_NONE) && route(SF_SB10, SF_MPI2_CS, SF_PULL_NONE) &&
           route(SF_SB11, SF_MPI2_DIO8, SF_PULL_DOWN) &&
           route(SF_SB12, SF_MPI2_DIO9, SF_PULL_DOWN) &&
           route(SF_SB13, SF_MPI2_DIO10, SF_PULL_DOWN) &&
           route(SF_SB14, SF_MPI2_DIO11, SF_PULL_DOWN) &&
           route(SF_SB15, SF_MPI2_DIO12, SF_PULL_DOWN) &&
           route(SF_SB16, SF_MPI2_DIO13, SF_PULL_DOWN) &&
           route(SF_SB17, SF_MPI2_DIO14, SF_PULL_DOWN) &&
           route(SF_SB18, SF_MPI2_DIO15, SF_PULL_DOWN) &&
           route(SF_SB19, SF_MPI2_DQS1, SF_PULL_DOWN);
}

static sf_err_t clock_prepare(void *user, const sf_clock_rates_t *next)
{
    (void)user;
    return next->hclk_hz < HCLK_MIN_HZ ? SF_ERR_BUSY : SF_OK;
}

static sf_clock_client_t clock_client = {.prepare = clock_prepare};
static bool clock_attached;
static bool prepared;
static uint32_t prepared_hz;

bool sf58_psram_prepare(void)
{
    if ((MPU->CTRL & MPU_CTRL_ENABLE_Msk) || (SCB->CCR & SCB_CCR_DC_Msk)) {
        return false;
    }
    /* On SF32LB58x, 144/168 MHz x16 DDR PSRAM requires HCLK at 240 MHz before
     * AHB array accesses to MPI1/MPI2 (matching SiFli-SDK bsp_init.c). Attach a
     * clock client to refuse lowering HCLK below 240 MHz once PSRAM is prepared. */
    if (sf_clock_get_hz(SF_CLOCK_HCLK) < HCLK_MIN_HZ && sf_clock_set_hclk(HCLK_MIN_HZ) != SF_OK) {
        return false;
    }
    if (!clock_attached) {
        if (sf_clock_attach(&clock_client) != SF_OK) {
            return false;
        }
        clock_attached = true;
    }
    prepared = true;
    return true;
}

static bool ensure_dll2(uint32_t device_hz, bool *acquired_now)
{
    *acquired_now = false;
    if (prepared_hz == device_hz) {
        return true;
    }
    if (prepared_hz != 0u) {
        return false;
    }
    if (sf_clock_acquire(SF_CLOCK_DLL2, 2u * device_hz) != SF_OK) {
        return false;
    }
    prepared_hz = device_hz;
    *acquired_now = true;
    return true;
}

static bool prepare_controller_clock(uint8_t controller, MPI_TypeDef *mpi)
{
    HPSYS_RCC_TypeDef *rcc = hwp_hpsys_rcc;
    sf_gate_t gate = controller == 1 ? SF_GATE_MPI1 : SF_GATE_MPI2;
    sf_clock_enable(gate);
    if (ll_mpi_is_enabled(mpi)) {
        /* Re-initializing an active bank (e.g. RAM boot after bootloader): reset cleanly. */
        ll_mpi_disable(mpi);
    }
    if (controller == 1) {
        ll_rcc_set_mpi1_clock_source(rcc, LL_RCC_MPI_CLKSRC_DLL2);
        sf_clock_reset(gate);
        return ll_rcc_get_mpi1_clock_source(rcc) == LL_RCC_MPI_CLKSRC_DLL2;
    }
    ll_rcc_set_mpi2_clock_source(rcc, LL_RCC_MPI_CLKSRC_DLL2);
    sf_clock_reset(gate);
    return ll_rcc_get_mpi2_clock_source(rcc) == LL_RCC_MPI_CLKSRC_DLL2;
}

static bool send(MPI_TypeDef *mpi, uint8_t opcode, uint32_t address, uint8_t alternate,
                 unsigned dummy, unsigned bytes)
{
    ll_mpi_clear_transfer_complete_flag(mpi);
    ll_mpi_set_command(mpi, LL_MPI_CS_1, opcode, address, alternate, dummy, bytes);
    for (unsigned n = SF_CLOCK_POLLS; !ll_mpi_get_transfer_complete_flag(mpi); --n) {
        if (!n) {
            ll_mpi_abort(mpi);
            return false;
        }
    }
    ll_mpi_clear_transfer_complete_flag(mpi);
    return !(mpi->SR & (MPI_SR_FUF | MPI_SR_FOF | MPI_SR_CSVF));
}

static bool mr_access(MPI_TypeDef *mpi, uint8_t opcode, uint32_t address, bool write,
                      unsigned rd_dummy, uint16_t *value)
{
    const unsigned dummy = write ? 0u : rd_dummy;
    ll_mpi_set_command_config(mpi, LL_MPI_CS_1, 7, 7, 3, 0, 0, dummy, 7, write);
    if (write) {
        ll_mpi_write_data(mpi, *value);
    }
    if (!send(mpi, opcode, address, 0, dummy, 2)) {
        return false;
    }
    if (!write) {
        *value = (uint16_t)ll_mpi_read_data(mpi);
    }
    return true;
}

static bool configure_hpi_x16(MPI_TypeDef *mpi, size_t size, uint32_t device_hz, uint16_t *id)
{
    const uint32_t format = MPI_HRCCR_IMODE | MPI_HRCCR_ADMODE | MPI_HRCCR_ADSIZE | MPI_HRCCR_DMODE;
    const bool fast_168 = (device_hz == HZ_168M);
    /* Timing & latency codes from SiFli-SDK bf0_hal_mpi_psram.c (144 MHz vs 168 MHz). */
    const uint32_t cs_max = fast_168 ? 1330u : 1140u;
    const uint32_t cshmin = fast_168 ? 8u : 5u;
    const uint32_t trcmin = fast_168 ? 20u : 17u;
    const uint32_t dly = fast_168 ? 7u : 10u;
    const unsigned w_lat = fast_168 ? 7u : 6u;
    const unsigned r_lat = w_lat * 2u; /* Fixed latency: 12 clocks @ 144M, 14 clocks @ 168M. */
    const uint16_t mr0 = fast_168 ? 0x31u : 0x2du;
    const uint16_t mr4 = fast_168 ? 0x20u : 0xc0u;
    uint16_t val, maker, density;

    ll_mpi_set_timing(mpi, 0xff);
    ll_mpi_set_comm_interval(mpi, 0x50005000);
    ll_mpi_set_alt_bytes(mpi, LL_MPI_CS_1, 0xff);
    ll_mpi_set_ahb_alt_bytes(mpi, 0xff);
    ll_mpi_set_protocol(mpi, LL_MPI_PROTO_XCCELA_OPI);
    ll_mpi_set_clock_div(mpi, 1); /* DDR divides DLL2 (288/336 MHz) by 2. */
    ll_mpi_set_cs_timing(mpi, cs_max, 6, cshmin, trcmin);
    ll_mpi_set_row_boundary_size(mpi, 7);
    ll_mpi_set_dqs_enable(mpi, 1);
    ll_mpi_set_dqs_delay(mpi, dly);
    ll_mpi_set_sck_delay(mpi, dly);
    ll_mpi_enable(mpi);

    /* Global reset returns the memory to default x8 latency even after a warm reboot. */
    ll_mpi_set_command_config(mpi, LL_MPI_CS_1, 7, 7, 3, 7, 1, 0, 0, 1);
    if (!send(mpi, RESET, 0, 0xff, 0, 1)) {
        return false;
    }
    sf_clock_wait_us(5);

    /* Enable x16 bus width and 2 KiB wrap burst in MR8, then switch controller to x16. */
    val = MR8;
    if (!mr_access(mpi, WRITE_MODE, 8, true, w_lat - 1u, &val)) {
        return false;
    }
    ll_mpi_set_x16_mode(mpi, 1);

    /* Program AHB array commands and switch to fixed latency. */
    ll_mpi_set_ahb_read_command(mpi, READ_ARRAY);
    ll_mpi_set_ahb_write_command(mpi, WRITE_ARRAY);
    ll_mpi_set_ahb_read_config(mpi, format | ((r_lat - 1u) << MPI_HRCCR_DCYC_Pos));
    ll_mpi_set_ahb_write_config(mpi, format | ((w_lat - 1u) << MPI_HWCCR_DCYC_Pos));

    ll_mpi_set_fix_latency(mpi, 1);
    val = mr0;
    if (!mr_access(mpi, WRITE_MODE, 0, true, w_lat - 1u, &val)) {
        return false;
    }
    val = mr4;
    if (!mr_access(mpi, WRITE_MODE, 4, true, w_lat - 1u, &val)) {
        return false;
    }

    if (!mr_access(mpi, READ_MODE, 1, false, w_lat - 1u, &maker) ||
        !mr_access(mpi, READ_MODE, 2, false, w_lat - 1u, &density)) {
        return false;
    }
    *id = (uint16_t)(((density & 0xffU) << 8) | (maker & 0xffU));
    ll_mpi_set_watchdog(mpi, MPI_WDTR_TIMEOUT);
    __DSB();

    const unsigned expected_code = size == SIZE_32M ? 7U : 5U;
    return (density & 7U) == expected_code;
}

static bool verify_bank(MPI_TypeDef *mpi, const sf_psram_config_t *cfg)
{
    /* Verify every address line while D-cache is still off. */
    volatile uint32_t *words = (volatile uint32_t *)cfg->base;
    size_t count = cfg->size / sizeof(*words);
    words[0] = 0x13579bdfU;
    for (size_t i = 1; i < count; i <<= 1) {
        words[i] = 0xa55a0000U ^ (uint32_t)i;
    }
    words[count - 1] = 0xcafef00dU;
    __DSB();
    for (size_t i = 1; i < count; i <<= 1) {
        if (words[i] != (0xa55a0000U ^ (uint32_t)i)) {
            return false;
        }
    }
    return words[0] == 0x13579bdfU && words[count - 1] == 0xcafef00dU &&
           !ll_mpi_get_watchdog_timeout_flag(mpi);
}

bool sf58_psram_start(const sf_psram_config_t *cfg, uint16_t *id)
{
    if (!prepared || !cfg || !id || (cfg->clock_hz != HZ_144M && cfg->clock_hz != HZ_168M) ||
        (cfg->size != SIZE_16M && cfg->size != SIZE_32M) || (MPU->CTRL & MPU_CTRL_ENABLE_Msk) ||
        (SCB->CCR & SCB_CCR_DC_Msk)) {
        return false;
    }

    MPI_TypeDef *mpi;
    if (cfg->controller == 1 && cfg->base == 0x60000000U) {
        mpi = hwp_mpi1;
    } else if (cfg->controller == 2 && cfg->base == 0x62000000U) {
        mpi = hwp_mpi2;
    } else {
        return false;
    }

    bool acquired_now = false;
    if (!ensure_dll2(cfg->clock_hz, &acquired_now)) {
        return false;
    }

    bool pads_ok = (cfg->controller == 1) ? route_mpi1_pads() : route_mpi2_pads();
    if (!pads_ok || !prepare_controller_clock(cfg->controller, mpi)) {
        if (acquired_now) {
            sf_clock_release(SF_CLOCK_DLL2);
            prepared_hz = 0u;
        }
        return false;
    }
    if (!configure_hpi_x16(mpi, cfg->size, cfg->clock_hz, id) || !verify_bank(mpi, cfg)) {
        ll_mpi_disable(mpi);
        if (acquired_now) {
            sf_clock_release(SF_CLOCK_DLL2);
            prepared_hz = 0u;
        }
        return false;
    }
    return true;
}
