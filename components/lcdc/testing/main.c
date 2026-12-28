#include "components/lcdc/lcdc.h"
#include "components/lcdc/dpi.h"
#include "components/cmsis/cm33.h"
#include "components/runtime/api.h"

_Alignas(4) static uint16_t pixels[8] = {0xF800, 0x07E0, 0x001F, 0xffff};
_Alignas(64) static uint32_t lines[2][1024];
_Alignas(64) static uint16_t frame[4][1024];
_Alignas(64) static uint16_t other[4][1024];

static unsigned completions;
static sf_err_t completion_error;

/* A word-aligned pixel buffer whose first word alone fits in the image's RAM.
 * The 256-byte retained window lies between the stack and the end of RAM. */
static uint16_t *last_ram_word(void)
{
    extern uint32_t __StackTop;
    return (uint16_t *)((uintptr_t)&__StackTop + 256 - sizeof(uint32_t));
}

static void presented(void *user, sf_err_t result)
{
    ++completions;
    completion_error = user == &completions ? result : SF_ERR_INVALID_STATE;
}

static int check_present(sf_lcdc_dpi_handle_t dpi)
{
    sf_display_t display = sf_lcdc_dpi_display(dpi);
    if (display.context != dpi || !display.wait || !display.framebuffer.present ||
        display.framebuffer.pixels != frame[0] || display.framebuffer.pixels2 != other[0]) {
        return __LINE__;
    }
    if (display.framebuffer.present(dpi, frame[0], presented, NULL) != SF_ERR_INVALID_ARG ||
        display.framebuffer.present(dpi, other[0], NULL, NULL) != SF_ERR_INVALID_ARG ||
        display.framebuffer.present(dpi, pixels, presented, NULL) != SF_ERR_INVALID_ARG) {
        return __LINE__;
    }
    /* Inject an underrun and a missing second marker. After either failure
     * the back must still be writable and eligible for another submission. */
    const sf_err_t results[] = {SF_OK, SF_ERR_IO, SF_ERR_TIMEOUT, SF_OK};
    for (unsigned i = 0; i < sizeof(results) / sizeof(results[0]); ++i) {
        void *back = display.framebuffer.pixels2;
        if (display.framebuffer.present(dpi, back, presented, &completions) != SF_OK ||
            display.framebuffer.present(dpi, back, presented, NULL) != SF_ERR_BUSY ||
            sf_lcdc_dpi_wait_frame(dpi) != SF_ERR_BUSY || sf_lcdc_dpi_close(dpi) != SF_ERR_BUSY ||
            sf_lcdc_dpi_display(dpi).width || completions != i) {
            return __LINE__;
        }
        if (display.wait(dpi) != results[i] || display.wait(dpi) != SF_OK || completions != i + 1 ||
            completion_error != results[i]) {
            return __LINE__;
        }
        display = sf_lcdc_dpi_display(dpi);
        if (display.framebuffer.pixels != (i == 3 ? frame[0] : other[0]) ||
            display.framebuffer.pixels2 != (i == 3 ? other[0] : frame[0])) {
            return __LINE__;
        }
    }
    if (sf_lcdc_dpi_close(dpi) != SF_OK || sf_lcdc_dpi_display(dpi).width ||
        display.wait(dpi) != SF_ERR_INVALID_STATE) {
        return __LINE__;
    }
    return 0;
}

static int check_dpi(sf_lcdc_handle_t closed)
{
    sf_lcdc_dpi_handle_t dpi;
    sf_lcdc_dpi_config_t config = {
        .width = 1024,
        .height = 4,
        .clock_hz = 48000000,
        .hsync = 24,
        .hbp = 136,
        .hfp = 160,
        .vsync = 3,
        .vbp = 21,
        .vfp = 12,
        .invert_pclk = true,
        .invert_hsync = true,
        .invert_vsync = true,
        .pixels = frame[0],
        .lines = {lines[0], lines[1]},
    };
    config.lines[1] = lines[0] + 16;
    if (sf_lcdc_dpi_open(&sf_lcdc1, &config, &dpi) != SF_ERR_INVALID_ARG) {
        return __LINE__;
    }
    config.lines[1] = lines[1];
    config.pixels = (uint16_t *)lines[0];
    if (sf_lcdc_dpi_open(&sf_lcdc1, &config, &dpi) != SF_ERR_INVALID_ARG) {
        return __LINE__;
    }
    config.pixels = frame[0];
    uint16_t *invalid[] = {frame[0] + 2, other[0] + 1, (uint16_t *)lines[0], last_ram_word()};
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        config.pixels2 = invalid[i];
        if (sf_lcdc_dpi_open(&sf_lcdc1, &config, &dpi) != SF_ERR_INVALID_ARG) {
            return __LINE__;
        }
    }
    config.pixels2 = NULL;
    config.hfp = 4096;
    if (sf_lcdc_dpi_open(&sf_lcdc1, &config, &dpi) != SF_ERR_INVALID_ARG) {
        return __LINE__;
    }
    config.hfp = 160;
    sf_err_t err = sf_lcdc_dpi_open(&sf_lcdc1, &config, &dpi);
    if (err == SF_ERR_NOT_SUPPORTED) {
        /* The 48 MHz handoff needs at least two cycles per DPI clock. */
        config.clock_hz = 24000000;
        err = sf_lcdc_dpi_open(&sf_lcdc1, &config, &dpi);
    }
    if (err != SF_OK) {
        return __LINE__;
    }
    sf_display_t display = sf_lcdc_dpi_display(dpi);
    if (display.mode != SF_DISPLAY_FRAMEBUFFER || display.format != SF_PIXEL_RGB565 ||
        display.width != 1024 || display.height != 4 || display.framebuffer.stride != 2048 ||
        display.framebuffer.pixels != frame[0] || display.framebuffer.pixels2 ||
        display.framebuffer.present || display.wait) {
        return __LINE__;
    }
    sf_lcdc_config_t qspi = {.clock_hz = 48000000, .read_hz = 2000000};
    if (sf_lcdc_open(&sf_lcdc1, &qspi, &closed) != SF_ERR_BUSY ||
        sf_lcdc_close(closed) != SF_ERR_INVALID_STATE || sf_lcdc_dpi_wait_frame(dpi) != SF_ERR_IO ||
        sf_lcdc_dpi_wait_frame(dpi) != SF_OK || sf_lcdc_dpi_wait_frame(dpi) != SF_ERR_TIMEOUT ||
        sf_lcdc_dpi_close(dpi) != SF_OK || sf_lcdc_dpi_wait_frame(dpi) != SF_ERR_INVALID_STATE) {
        return __LINE__;
    }
    config.pixels2 = other[0];
    if (sf_lcdc_dpi_open(&sf_lcdc1, &config, &dpi) != SF_OK) {
        return __LINE__;
    }
    return check_present(dpi);
}

struct transfer {
    unsigned calls;
    sf_err_t result;
};

static void transferred(void *user, sf_err_t result)
{
    struct transfer *job = user;
    ++job->calls;
    job->result = result;
}

static int check_async(sf_lcdc_handle_t lcd, uint32_t ram)
{
    struct transfer job = {0};
    if (sf_lcdc_wait(lcd) != SF_OK ||
        sf_lcdc_write_rgb565_async(lcd, ram, pixels, 4, 2, NULL, &job) != SF_ERR_INVALID_ARG ||
        sf_lcdc_write_rgb565_async(lcd, ram, pixels + 1, 4, 2, transferred, &job) !=
            SF_ERR_INVALID_ARG ||
        sf_lcdc_write_rgb565_async(lcd, 0x03000a00, pixels, 4, 2, transferred, &job) !=
            SF_ERR_TIMEOUT ||
        sf_lcdc_wait(lcd) != SF_OK || job.calls) {
        return __LINE__;
    }
    const struct {
        bool deliver_irq;
        bool completes_in_irq;
        sf_err_t result;
    } cases[] = {
        {true, true, SF_OK},
        {true, true, SF_ERR_IO},       /* Overflow with simultaneous EOF. */
        {true, false, SF_ERR_TIMEOUT}, /* Spurious IRQ without EOF. */
        {true, false, SF_OK},          /* EOF before BUSY drops. */
        {true, false, SF_ERR_TIMEOUT}, /* BUSY stuck high after EOF. */
        {false, false, SF_OK},         /* Missed IRQ. */
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        job = (struct transfer){0};
        if (sf_lcdc_write_rgb565_async(lcd, ram, pixels, 4, 2, transferred, &job) != SF_OK ||
            sf_lcdc_write_rgb565_async(lcd, ram, pixels, 4, 2, transferred, &job) != SF_ERR_BUSY ||
            sf_lcdc_write_rgb565(lcd, ram, pixels, 4, 2) != SF_ERR_BUSY ||
            sf_lcdc_write(lcd, 0x02001100, NULL, 0) != SF_ERR_BUSY ||
            sf_lcdc_close(lcd) != SF_ERR_BUSY || job.calls) {
            return __LINE__;
        }
        if (cases[i].deliver_irq) {
            __VECTOR_TABLE[16 + LCDC1_IRQn]();
        }
        if (job.calls != cases[i].completes_in_irq ||
            sf_lcdc_wait(lcd) != (cases[i].completes_in_irq ? SF_OK : cases[i].result)) {
            return __LINE__;
        }
        /* A stale vector cannot deliver a second completion. */
        __VECTOR_TABLE[16 + LCDC1_IRQn]();
        if (job.calls != 1 || job.result != cases[i].result || sf_lcdc_wait(lcd) != SF_OK) {
            return __LINE__;
        }
    }
    return 0;
}

int sf_app_main(void)
{
    sf_lcdc_handle_t lcd = NULL;
    sf_lcdc_config_t config = {.clock_hz = 48000000, .read_hz = 1000};
    if (sf_lcdc_open(&sf_lcdc1, &config, &lcd) != SF_ERR_NOT_SUPPORTED) {
        return __LINE__;
    }
    config.read_hz = 2000000;
    if (sf_lcdc_open(&sf_lcdc1, &config, &lcd) != SF_OK ||
        sf_lcdc_open(&sf_lcdc1, &config, &lcd) != SF_ERR_BUSY) {
        return __LINE__;
    }
    uint8_t id[3] = {0};
    const uint8_t column[4] = {0, 8, 1, 0x8d};
    if (sf_lcdc_read(lcd, 0x03000400, id, sizeof(id)) != SF_OK || id[0] != 0x33 || id[1] != 0x11 ||
        id[2] || sf_lcdc_write(lcd, 0x02001100, NULL, 0) != SF_OK ||
        sf_lcdc_write(lcd, 0x02002a00, column, 4) != SF_OK) {
        return __LINE__;
    }
    const uint32_t ram = 0x32002c00;
    if (sf_lcdc_write(lcd, 1, column, 5) != SF_ERR_INVALID_ARG ||
        sf_lcdc_read(lcd, 2, id, 0) != SF_ERR_INVALID_ARG ||
        sf_lcdc_write_rgb565(lcd, ram, pixels + 1, 2, 2) != SF_ERR_INVALID_ARG ||
        sf_lcdc_write_rgb565(lcd, ram, pixels, 1, 2) != SF_ERR_INVALID_ARG ||
        sf_lcdc_write_rgb565(lcd, ram, pixels, 4, 0) != SF_ERR_INVALID_ARG ||
        sf_lcdc_write_rgb565(lcd, ram, last_ram_word(), 4, 2) != SF_ERR_INVALID_ARG) {
        return __LINE__;
    }
    /* Inject overflow, missing EOF and a stalled single transfer. */
    if (sf_lcdc_write_rgb565(lcd, ram, pixels, 4, 2) != SF_ERR_IO ||
        sf_lcdc_write_rgb565(lcd, ram, pixels, 4, 2) != SF_ERR_TIMEOUT ||
        sf_lcdc_write_rgb565(lcd, ram, pixels, 4, 2) != SF_OK ||
        sf_lcdc_read(lcd, 0x03000a00, id, 1) != SF_ERR_TIMEOUT || id[0] != 0x33 ||
        sf_lcdc_write(lcd, 0x02002800, NULL, 0) != SF_OK) {
        return __LINE__;
    }
    int err = check_async(lcd, ram);
    if (err) {
        return err;
    }
    if (sf_lcdc_close(lcd) != SF_OK || sf_lcdc_close(lcd) != SF_ERR_INVALID_STATE ||
        sf_lcdc_wait(lcd) != SF_ERR_INVALID_STATE) {
        return __LINE__;
    }
    return check_dpi(lcd);
}
