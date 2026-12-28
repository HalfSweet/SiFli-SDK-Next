/* The 16 MiB PSRAM on MPI1 of the SF32LB57 packages. One part number ships with
 * memories of two makers, which differ in protocol and pads. The package ID tells
 * them apart. Timing and pads follow SiFli-SDK 4188917, bsp_psram.c and
 * bf0_hal_mpi_psram.c. */
#include "port.h"
#include "sf57.h"
#include "components/clock/chip.h"
#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "components/pinmux/pinmux.h"
#include "ll_hpsys_cfg.h"
#include "ll_mpi.h"
#include "ll_pmuc.h"

/* PSRAM type of MPI1, bits 5:4 of the package ID. */
enum { XCCELA, HYPERBUS };

enum {
    DEVICE_HZ = 144000000,
    SIZE = 0x1000000,
    DUMMY_CYCLES = 5, /* Six clocks of latency. */
    /* HyperBus commands. */
    READ_ID = 0xc0,
    READ_CONFIG = 0xe0,
    WRITE_CONFIG = 0x60,
    CONFIG_ADDRESS = 0x10000,
    CR0 = 0x8f14, /* 128-byte bursts, variable latency, six initial clocks. */
    /* Xccela commands. */
    READ_ARRAY = 0x00,
    READ_MODE = 0x40,
    WRITE_ARRAY = 0x80,
    WRITE_MODE = 0xc0,
    RESET = 0xff,
    FIXED_DUMMY_CYCLES = 11, /* Fixed latency reads take twice six clocks. */
    MR0 = 0x2d,              /* Fixed latency for six clocks. */
    MR4 = 0xc0,              /* Six clocks of write latency. */
    MR8 = 0x03,              /* 2 KiB bursts. */
};

static bool prepare_clock(MPI_TypeDef *mpi)
{
    HPSYS_RCC_TypeDef *rcc = hwp_hpsys_rcc;
    /* DLL2 may already supply the NOR. The first check allows a retry, and the
     * bank keeps its clock until reset. */
    static bool acquired;
    if (!acquired) {
        acquired = sf_clock_acquire(SF_CLOCK_DLL2, 2 * DEVICE_HZ) == SF_OK;
    }
    if (!acquired) {
        return false;
    }
    sf_clock_enable(SF_GATE_MPI1);
    if (ll_mpi_is_enabled(mpi)) {
        return false;
    }
    ll_rcc_set_mpi1_clock_source(rcc, LL_RCC_MPI_CLKSRC_DLL2);
    sf_clock_reset(SF_GATE_MPI1);
    return ll_rcc_get_mpi1_clock_source(rcc) == LL_RCC_MPI_CLKSRC_DLL2;
}

/* Keep the fixed pad/signal pairs visible to the compiler. */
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

static bool route_pads(unsigned type)
{
    /* The pads that a memory leaves open keep their boot routing, input and pulls. */
    bool ok =
        sf_pin_set_drive(SF_SA00, SF_DRIVE_1) == SF_OK &&
        route(SF_SA01, SF_MPI1_DIO0, SF_PULL_DOWN) && route(SF_SA02, SF_MPI1_DIO1, SF_PULL_DOWN) &&
        route(SF_SA03, SF_MPI1_DIO2, SF_PULL_DOWN) && route(SF_SA04, SF_MPI1_DIO3, SF_PULL_DOWN);
    if (type == XCCELA) {
        return ok && route(SF_SA05, SF_MPI1_DIO4, SF_PULL_DOWN) &&
               route(SF_SA06, SF_MPI1_DIO5, SF_PULL_DOWN) &&
               route(SF_SA07, SF_MPI1_DIO6, SF_PULL_DOWN) &&
               route(SF_SA08, SF_MPI1_DIO7, SF_PULL_DOWN) &&
               route(SF_SA09, SF_MPI1_DQSDM, SF_PULL_DOWN) &&
               sf_pin_set_drive(SF_SA10, SF_DRIVE_1) == SF_OK &&
               route(SF_SA11, SF_MPI1_CLK, SF_PULL_NONE) &&
               route(SF_SA12, SF_MPI1_CS, SF_PULL_NONE);
    }
    return ok && route(SF_SA05, SF_MPI1_CS, SF_PULL_NONE) &&
           sf_pin_set_drive(SF_SA06, SF_DRIVE_1) == SF_OK &&
           route(SF_SA07, SF_MPI1_CLK, SF_PULL_NONE) &&
           route(SF_SA08, SF_MPI1_DIO4, SF_PULL_DOWN) &&
           route(SF_SA09, SF_MPI1_DIO5, SF_PULL_DOWN) &&
           route(SF_SA10, SF_MPI1_DIO6, SF_PULL_DOWN) &&
           route(SF_SA11, SF_MPI1_DIO7, SF_PULL_DOWN) &&
           route(SF_SA12, SF_MPI1_DQSDM, SF_PULL_DOWN);
}

static unsigned memory_type(void)
{
    /* IDR holds the chip's copy of PKGID in eFuse. */
    return _FLD2VAL(HPSYS_CFG_IDR_PID, hwp_hpsys_cfg->IDR) >> 4 & 3;
}

static bool prepared;

bool sf57_psram_prepare(void)
{
    const unsigned type = memory_type();
    if (type > HYPERBUS || (MPU->CTRL & MPU_CTRL_ENABLE_Msk) || (SCB->CCR & SCB_CCR_DC_Msk) ||
        !prepare_clock(hwp_mpi1)) {
        return false;
    }
    ll_pmuc_peri_ldo_enable(hwp_pmuc, PMUC_PERI_LDO_EN_LDO18, PMUC_PERI_LDO_LDO18_PD_VOUT);
    sf_clock_wait_us(1000);
    prepared = route_pads(type);
    return prepared;
}

static bool calibrate(MPI_TypeDef *mpi)
{
    /* Measure the low half-cycle and sample at its midpoint. */
    unsigned low = 128, high = 128;
    ll_mpi_calibration_enable(mpi);
    for (unsigned tap = 0; tap < 128; ++tap) {
        ll_mpi_set_sck_delay(mpi, tap);
        sf_clock_wait_us(10);
        if (!ll_mpi_get_calibration_clk_phase(mpi)) {
            if (low == 128) {
                low = tap;
            }
        } else if (low < tap) {
            high = tap;
            break;
        }
    }
    ll_mpi_calibration_disable(mpi);
    if (high == 128 || high - low < 10) {
        return false;
    }
    unsigned midpoint = (high - low) / 2;
    ll_mpi_set_dqs_delay(mpi, midpoint);
    ll_mpi_set_sck_delay(mpi, midpoint - 5);
    return true;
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
    return !(mpi->SR & (MPI_SR_TOF | MPI_SR_ROF | MPI_SR_CSVF));
}

/* Transfer the two bytes of a register, the one on the bus first in the low byte. */
static bool command(MPI_TypeDef *mpi, uint8_t opcode, uint32_t address, bool write, uint16_t *value)
{
    /* The HyperBus format includes the alternate byte. */
    const unsigned dummy = write ? 0 : DUMMY_CYCLES;
    const unsigned abmode = memory_type() == HYPERBUS ? 7 : 0;
    ll_mpi_set_command_config(mpi, LL_MPI_CS_1, 7, 7, 3, abmode, 0, dummy, 7, write);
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

static bool start_hyperbus(MPI_TypeDef *mpi, uint16_t *id)
{
    const uint32_t format = MPI_HRCCR_IMODE | MPI_HRCCR_ADMODE | MPI_HRCCR_ADSIZE |
                            MPI_HRCCR_ABMODE | (DUMMY_CYCLES << MPI_HRCCR_DCYC_Pos) |
                            MPI_HRCCR_DMODE;
    uint16_t config = (uint16_t)__REV16(CR0);
    ll_mpi_set_protocol(mpi, LL_MPI_PROTO_HYPERRAM);
    if (!command(mpi, WRITE_CONFIG, CONFIG_ADDRESS, true, &config) ||
        !command(mpi, READ_CONFIG, CONFIG_ADDRESS, false, &config) || __REV16(config) != CR0 ||
        !command(mpi, READ_ID, 0, false, id)) {
        return false;
    }
    *id = (uint16_t)__REV16(*id);
    ll_mpi_set_ahb_read_config(mpi, format);
    ll_mpi_set_ahb_write_config(mpi, format);
    /* Winbond ID0 encodes column and row counts minus one, in 16-bit words. */
    return (*id & 15) == 6 && ((*id >> 4) & 15) + ((*id >> 8) & 31) + 3 == 24;
}

static bool start_xccela(MPI_TypeDef *mpi, uint16_t *id)
{
    const uint32_t format = MPI_HRCCR_IMODE | MPI_HRCCR_ADMODE | MPI_HRCCR_ADSIZE | MPI_HRCCR_DMODE;
    static const uint8_t modes[][2] = {{8, MR8}, {0, MR0}, {4, MR4}};
    uint16_t maker, density;
    ll_mpi_set_protocol(mpi, LL_MPI_PROTO_XCCELA_OPI);
    /* The memory keeps its latency across a chip reset. Return it to the defaults. */
    ll_mpi_set_command_config(mpi, LL_MPI_CS_1, 7, 7, 3, 7, 1, 0, 0, 1);
    if (!send(mpi, RESET, 0, 0xff, 0, 1)) {
        return false;
    }
    sf_clock_wait_us(3);
    for (unsigned i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
        uint16_t value = modes[i][1];
        if (!command(mpi, WRITE_MODE, modes[i][0], true, &value)) {
            return false;
        }
    }
    if (!command(mpi, READ_MODE, 1, false, &maker) ||
        !command(mpi, READ_MODE, 2, false, &density)) {
        return false;
    }
    *id = (uint16_t)((density & 0xff) << 8 | (maker & 0xff));
    ll_mpi_set_ahb_read_command(mpi, READ_ARRAY);
    ll_mpi_set_ahb_write_command(mpi, WRITE_ARRAY);
    ll_mpi_set_ahb_read_config(mpi, format | FIXED_DUMMY_CYCLES << MPI_HRCCR_DCYC_Pos);
    ll_mpi_set_ahb_write_config(mpi, format | DUMMY_CYCLES << MPI_HWCCR_DCYC_Pos);
    return (density & 7) == 5; /* 16 MiB. */
}

static bool configure(MPI_TypeDef *mpi, uint16_t *id)
{
    ll_mpi_set_timing(mpi, 0xff);
    ll_mpi_set_comm_interval(mpi, 0x50005000);
    ll_mpi_set_alt_bytes(mpi, LL_MPI_CS_1, 0xff);
    ll_mpi_set_ahb_alt_bytes(mpi, 0xff);
    ll_mpi_set_opi_mode(mpi, 1);
    ll_mpi_set_clock_div(mpi, 1); /* DDR divides the 288 MHz input by two. */
    if (!calibrate(mpi)) {
        return false;
    }
    ll_mpi_set_cs_timing(mpi, 1140, 6, 5, 17);
    ll_mpi_set_row_boundary_size(mpi, 7);
    ll_mpi_enable(mpi);
    if (!(memory_type() == HYPERBUS ? start_hyperbus(mpi, id) : start_xccela(mpi, id))) {
        return false;
    }
    ll_mpi_set_watchdog(mpi, MPI_WDTR_EN | MPI_WDTR_TIMEOUT);
    __DSB();
    return true;
}

static bool verify_bank(MPI_TypeDef *mpi, const sf_psram_config_t *cfg)
{
    /* Cold start only. Check every address line before TLSF owns any bytes.
     * D-cache is still off, so wrapped banks cannot pass through cache hits. */
    volatile uint32_t *words = (volatile uint32_t *)cfg->base;
    size_t count = cfg->size / sizeof(*words);
    words[0] = 0x13579bdf;
    for (size_t i = 1; i < count; i <<= 1) {
        words[i] = 0xa55a0000 ^ i;
    }
    words[count - 1] = 0xcafef00d;
    __DSB();
    for (size_t i = 1; i < count; i <<= 1) {
        if (words[i] != (0xa55a0000 ^ i)) {
            return false;
        }
    }
    return words[0] == 0x13579bdf && words[count - 1] == 0xcafef00d &&
           !ll_mpi_get_watchdog_timeout_flag(mpi);
}

bool sf57_psram_start(const sf_psram_config_t *cfg, uint16_t *id)
{
    MPI_TypeDef *mpi = hwp_mpi1;
    if (!prepared || !cfg || !id || cfg->controller != 1 || cfg->clock_hz != DEVICE_HZ ||
        cfg->base != 0x60000000 || cfg->size != SIZE || (MPU->CTRL & MPU_CTRL_ENABLE_Msk) ||
        (SCB->CCR & SCB_CCR_DC_Msk) || ll_mpi_is_enabled(mpi)) {
        return false;
    }
    if (!configure(mpi, id) || !verify_bank(mpi, cfg)) {
        ll_mpi_disable(mpi);
        return false;
    }
    return true;
}
