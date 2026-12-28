/*
 * SPDX-FileCopyrightText: 2019-2026 SiFli Technologies(Nanjing) Co., Ltd
 * SPDX-License-Identifier: Apache-2.0
 *
 * The NOR on MPI2 or MPI3. Setup follows bf0_hal_mpi.c, bf0_hal_mpi_ex.c and the pin
 * tables of the boot loader in SiFli-SDK. Reads and programs use four data lines on
 * devices that are known to be set up for them. Otherwise reads use two and programs one.
 */
#include "components/clock/clock.h"
#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "components/flash_stub/port.h"
#include "components/gpio/gpio.h"
#include "components/pinmux/pinmux.h"

#include "ll_aes.h"
#include "ll_mpi.h"
#include "ll_pmuc.h"
#include "ll_rcc.h"

enum {
    WREN = 0x06,
    WREN_VOLATILE = 0x50,
    WRSR = 0x01,
    RDSR = 0x05,
    RDSR2 = 0x35,
    WRSR2 = 0x31,
    RDID = 0x9f,
    RELEASE = 0xab, /* From deep power-down. */
    RESET_ENABLE = 0x66,
    RESET = 0x99,
    ERASE_CHIP = 0xc7,

    SR_WIP = 1,
    SR2_QE = 2,        /* DIO2 and DIO3 are data lines instead of WP and HOLD. */
    SR_PROTECT = 0x7c, /* BP0..BP4 or TB and SEC, depending on the vendor. */

    /* DLL2 runs at 288 MHz without following HCLK. bsp_init.c of the boards in SiFli-SDK
     * uses 96 MHz on MPI2 of SF32LB57 and 72 MHz elsewhere. */
    SOURCE_HZ = 288000000,

    SBUS = 0x50000000, /* Bus masters see the NOR at this distance from the CPU. */
};

/* The commands with an address, for 24 and for 32 address bits. */
typedef struct {
    uint8_t read, quad_read, program, quad_program, erase_4k, erase_32k, erase_64k, size;
} commands_t;
static const commands_t three_bytes = {0x3b, 0x6b, 0x02, 0x32, 0x20, 0x52, 0xd8, 2};
static const commands_t four_bytes = {0x3c, 0x6c, 0x12, 0x34, 0x21, 0x5c, 0xdc, 3};

#define COMMAND  (1u << MPI_CCR1_IMODE_Pos)
#define ADDRESS  ((1u << MPI_CCR1_ADMODE_Pos) | ((uint32_t)use->size << MPI_CCR1_ADSIZE_Pos))
#define DATA_IN  (1u << MPI_CCR1_DMODE_Pos)
#define DATA_OUT (DATA_IN | (1u << MPI_CCR1_FMODE_Pos))

static MPI_TypeDef *mpi;
static const commands_t *use;
static bool quad;
static nor_info_t nor;

static void finish(void)
{
    while (!ll_mpi_get_transfer_complete_flag(mpi)) {
    }
    ll_mpi_clear_transfer_complete_flag(mpi);
}

static void start(uint32_t config, uint8_t command, uint32_t offset)
{
    mpi->CCR1 = config;
    mpi->AR1 = offset;
    mpi->CMDR1 = command;
}

static void issue(uint32_t config, uint8_t command, uint32_t offset)
{
    start(config, command, offset);
    finish();
}

static uint32_t read_register(uint8_t command, unsigned size)
{
    mpi->DLR1 = size - 1;
    issue(COMMAND | DATA_IN, command, 0);
    return mpi->DR & (UINT32_MAX >> (32 - 8 * size));
}

bool nor_busy(void)
{
    return read_register(RDSR, 1) & SR_WIP;
}

static bool wait_ready(uint32_t limit_ms)
{
    const uint32_t from = port_ms();
    while (nor_busy()) {
        if (port_ms() - from > limit_ms) {
            return false;
        }
    }
    return true;
}

#define PIN(pad, function, pulls)                                                                  \
    (void)sf_pin_configure(pad, &(const sf_pin_config_t){.signal = function,                       \
                                                         .pull = pulls,                            \
                                                         .input = SF_INPUT_ENABLE,                 \
                                                         .drive = SF_DRIVE_1})
#define PINS(n, clk, cs, dio0, dio1, dio2, dio3)                                                   \
    PIN(clk, SF_MPI##n##_CLK, SF_PULL_NONE);                                                       \
    PIN(cs, SF_MPI##n##_CS, SF_PULL_NONE);                                                         \
    PIN(dio0, SF_MPI##n##_DIO0, SF_PULL_DOWN);                                                     \
    PIN(dio1, SF_MPI##n##_DIO1, SF_PULL_DOWN);                                                     \
    PIN(dio2, SF_MPI##n##_DIO2, SF_PULL_UP);                                                       \
    PIN(dio3, SF_MPI##n##_DIO3, SF_PULL_UP)

static void settle(uint32_t ms)
{
    const uint32_t from = port_ms();
    while (port_ms() - from <= ms) {
    }
}

/* The host interrupts the boot ROM before it supplies the NOR. */
static void supply(void)
{
    const uint32_t id = hwp_hpsys_cfg->IDR;
#ifdef SF32LB57X
    /* As board_init() of the boot ROM: a clear bit asks for the internal regulator. */
    enum { NO_LDO18 = 1 << 10, NO_LDO33 = 1 << 11 };
    if (!(id & NO_LDO18)) {
        ll_pmuc_peri_ldo_enable(hwp_pmuc, PMUC_PERI_LDO_EN_LDO18, PMUC_PERI_LDO_LDO18_PD_VOUT);
    }
    if (!(id & NO_LDO33)) {
        ll_pmuc_peri_ldo_enable(hwp_pmuc, PMUC_PERI_LDO_EN_VDD33_LDO2,
                                PMUC_PERI_LDO_VDD33_LDO2_PD_VOUT);
    }
#else
    /* Revisions A4 and B4, the parts with a letter, lack the 3.3 V regulators. */
    const uint32_t revision = id & HPSYS_CFG_IDR_REVID_Msk;
    if (revision != 0x07 && revision != 0x0f) {
        ll_pmuc_peri_ldo_enable(hwp_pmuc, PMUC_PERI_LDO_EN_VDD33_LDO2, PMUC_PERI_LDO_VDD33_LDO2_PD);
    }
#endif
}

/* SiFli's reference design switches an external NOR with this pin, and so does the ROM. */
static void switch_on(void)
{
    static const sf_gpio_line_t line = {&sf_gpio1, SF_PA21 - SF_PA00};
    (void)sf_gpio_configure(line, SF_GPIO_OUTPUT_HIGH);
    PIN(SF_PA21, SF_GPIO, SF_PULL_NONE);
}

/* Clock and connect the controller that owns the address, if there is one. */
static bool connect(uint32_t base)
{
    HPSYS_RCC_TypeDef *rcc = hwp_hpsys_rcc;
    if (base == 0x12000000) {
        mpi = hwp_mpi2;
        sf_clock_enable(SF_GATE_MPI2);
#ifdef SF32LB57X
        PINS(2, SF_SB12, SF_SB06, SF_SB10, SF_SB05, SF_SB04, SF_SB11);
        ll_mpi_set_clock_div(mpi, 3);
#else
        switch_on();
        PINS(2, SF_PA16, SF_PA12, SF_PA15, SF_PA13, SF_PA14, SF_PA17);
        ll_mpi_set_clock_div(mpi, 4);
#endif
        ll_rcc_set_mpi2_clock_source(rcc, LL_RCC_MPI_CLKSRC_DLL2);
        return true;
    }
#ifdef SF32LB57X
    if (base == 0x14000000) {
        mpi = hwp_mpi3;
        sf_clock_enable(SF_GATE_MPI3);
        switch_on();
        PINS(3, SF_PA16, SF_PA12, SF_PA15, SF_PA13, SF_PA14, SF_PA17);
        ll_mpi_set_clock_div(mpi, 4);
        ll_rcc_set_mpi3_clock_source(rcc, LL_RCC_MPI_CLKSRC_DLL2);
        return true;
    }
#endif
    return false;
}

/* Clear the protection bits until the next power cycle. The second status byte goes with
 * them, because some devices reset it when only one is written. */
static void unprotect(void)
{
    const uint32_t low = read_register(RDSR, 1);
    if (!(low & SR_PROTECT)) {
        return;
    }
    const uint32_t high = read_register(RDSR2, 1);
    issue(COMMAND, WREN_VOLATILE, 0);
    mpi->DLR1 = 1;
    mpi->DR = (low & ~(uint32_t)SR_PROTECT) | high << 8;
    issue(COMMAND | DATA_OUT, WRSR, 0);
    (void)wait_ready(100);
}

/* Puya, GigaDevice and Winbond share the place of the bit and the commands. The wiring is
 * known for a NOR in the package. An external one uses four lines if it is set up so. */
static bool enable_quad(uint32_t maker)
{
    if (maker != 0x85 && maker != 0xc8 && maker != 0xef) {
        return false;
    }
    const uint32_t status = read_register(RDSR2, 1);
    if (status & SR2_QE) {
        return true;
    }
#ifdef SF32LB57X
    if (mpi == hwp_mpi2) {
        issue(COMMAND, WREN_VOLATILE, 0);
        mpi->DLR1 = 0;
        mpi->DR = status | SR2_QE;
        issue(COMMAND | DATA_OUT, WRSR2, 0);
        (void)wait_ready(100);
        return read_register(RDSR2, 1) & SR2_QE;
    }
#endif
    return false;
}

uint8_t nor_open(uint32_t address, const nor_info_t **info)
{
    *info = &nor;
    const uint32_t base = address & 0xfe000000;
    if (nor.size && nor.base == base) {
        return STUB_E_NONE;
    }
    static bool clocked;
    if (!clocked) {
        if (sf_clock_acquire(SF_CLOCK_DLL2, SOURCE_HZ) != SF_OK) {
            return STUB_E_NO_NOR;
        }
        clocked = true;
    }
    nor = (nor_info_t){0};
    supply();
    if (!connect(base)) {
        return STUB_E_NO_NOR;
    }
    settle(5);
    mpi->CR = 0;
    mpi->TIMR = 0xff;
    mpi->CIR = 0x50005000;
    mpi->ABR1 = 0xff;
    mpi->HRABR = 0xff;
    mpi->AAOAR = 0;
    mpi->CR = MPI_CR_EN;
    ll_mpi_flush_fifo(mpi);
#ifdef SF32LB57X
    ll_mpi_set_sck_invert(mpi, 1); /* Sample later. Needed above 60 MHz. */
#endif

    use = &three_bytes;
    issue(COMMAND, RELEASE, 0);
    settle(1);
    /* An erase goes on when the chip restarts, for minutes if it is one of the whole NOR.
     * A line that nothing drives can look busy too. */
    if (read_register(RDSR, 1) == 0xff) {
        return STUB_E_NO_NOR;
    }
    if (!wait_ready(100)) {
        return STUB_E_BUSY;
    }
    /* Leave modes that the application selected, such as four-byte addresses. */
    issue(COMMAND, RESET_ENABLE, 0);
    issue(COMMAND, RESET, 0);
    settle(1);
    const uint32_t jedec = read_register(RDID, 3);
    const uint32_t maker = jedec & 0xff, capacity = jedec >> 16;
    if (!maker || maker == 0xff || capacity < 0x10 || capacity > 0x19) {
        return STUB_E_NO_NOR;
    }
    unprotect();
    quad = enable_quad(maker);
    if (capacity > 0x18) {
        use = &four_bytes;
    }
    ll_mpi_set_ahb_read_command(mpi, quad ? use->quad_read : use->read);
    mpi->HRCCR = (1u << MPI_HRCCR_IMODE_Pos) | (1u << MPI_HRCCR_ADMODE_Pos) |
                 ((uint32_t)use->size << MPI_HRCCR_ADSIZE_Pos) | (8u << MPI_HRCCR_DCYC_Pos) |
                 ((quad ? 3u : 2u) << MPI_HRCCR_DMODE_Pos);
    nor = (nor_info_t){base, 1u << capacity, jedec};
    return STUB_E_NONE;
}

void nor_erase(uint32_t address, uint32_t size)
{
    issue(COMMAND, WREN, 0);
    issue(COMMAND | ADDRESS,
          size == STUB_SECTOR ? use->erase_4k
          : size == 32 * 1024 ? use->erase_32k
                              : use->erase_64k,
          address - nor.base);
}

void nor_erase_chip(void)
{
    issue(COMMAND, WREN, 0);
    issue(COMMAND, ERASE_CHIP, 0);
}

void nor_program(uint32_t address, const uint32_t page[STUB_PAGE / 4])
{
    issue(COMMAND, WREN, 0);
    mpi->DLR1 = STUB_PAGE - 1;
    /* The FIFO holds a quarter of the page. The clock stops while it is empty. */
    for (unsigned i = 0; i < 8; ++i) {
        mpi->DR = page[i];
    }
    const uint32_t data = quad ? DATA_OUT | (3u << MPI_CCR1_DMODE_Pos) : DATA_OUT;
    start(COMMAND | ADDRESS | data, quad ? use->quad_program : use->program, address - nor.base);
    for (unsigned i = 8; i < STUB_PAGE / 4; ++i) {
        while (ll_mpi_is_tx_fifo_full(mpi)) {
        }
        mpi->DR = page[i];
    }
    finish();
}

const uint32_t *nor_view(uint32_t address)
{
    return (const uint32_t *)(uintptr_t)address;
}

bool nor_digest(uint32_t sector, uint8_t out[STUB_DIGEST])
{
    AES_ACC_TypeDef *aes = hwp_aes_acc;
    sf_clock_enable(SF_GATE_AES);
    ll_aes_hash_reset(aes);
    ll_aes_hash_release_reset(aes);
    const uint32_t mode = LL_AES_HASH_MODE_SHA256;
    /* The initial value that gets loaded depends on the mode that is set already. */
    aes->HASH_SETTING = mode;
    aes->HASH_SETTING = mode | AES_ACC_HASH_SETTING_HASH_IV_LOAD;
    aes->HASH_SETTING = mode | AES_ACC_HASH_SETTING_DO_PADDING;
    ll_aes_hash_set_dma_in(aes, sector + SBUS);
    ll_aes_hash_set_dma_data_size(aes, STUB_SECTOR);
    __DSB();
    ll_aes_hash_start(aes);
    const uint32_t from = port_ms();
    while (ll_aes_is_hash_busy(aes)) {
        if (port_ms() - from > 100) {
            return false;
        }
    }
    const uint32_t status = aes->IRQ;
    aes->IRQ = status;
    for (unsigned i = 0; i < STUB_DIGEST / 4; ++i) {
        const uint32_t word = ll_aes_hash_get_result_word(aes, i);
        __builtin_memcpy(out + 4 * i, &word, 4);
    }
    return !(status & (AES_ACC_IRQ_HASH_BUS_ERR_RAW_STAT | AES_ACC_IRQ_HASH_PAD_ERR_RAW_STAT));
}
