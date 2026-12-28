#include "components/lcdc/dpi.h"
#include "components/lcdc/internal.h"
#include "components/memory/regions.h"

struct sf_lcdc_dpi {
    LCD_IF_TypeDef *regs;
    sf_lcdc_dpi_config_t config;
    uint32_t polls;
    uint32_t frame_ms; /* One scan, rounded up. */
    volatile enum { IDLE, PRESENTING, DRAINING } state;
    volatile sf_err_t result; /* From the IRQ to the waiting task, BUSY until then. */
    sf_display_done_t done;
    void *user;
    uint8_t markers, pclk;
    bool fractional;
};

static struct sf_lcdc_dpi output;
/* The scan never pauses, so its pixel clock cannot follow a change. */
static sf_clock_client_t clock = {.prepare = sf_clock_refuse};
enum {
    ERROR_EVENTS = LCD_IF_IRQ_ICB_OF_RAW_STAT | LCD_IF_IRQ_DPI_UDR_RAW_STAT,
    EVENTS = ERROR_EVENTS | LCD_IF_IRQ_DPIL_INTR_RAW_STAT,
    INTERRUPTS = LCD_IF_SETTING_ICB_OF_MASK | LCD_IF_SETTING_DPI_UDR_MASK |
        LCD_IF_SETTING_DPIL_INTR_MASK,
};

static bool overlap(const void *a, size_t length_a, const void *b, size_t length_b)
{
    uintptr_t p = (uintptr_t)a;
    uintptr_t q = (uintptr_t)b;
    return p <= q ? q - p < length_a : p - q < length_b;
}

static bool buffers_valid(const sf_lcdc_dpi_config_t *config)
{
    const uint16_t *front = config->pixels;
    const uint16_t *back = config->pixels2;
    size_t frame = (size_t)config->width * config->height * sizeof(uint16_t);
    if (!sf_lcdc_valid_rgb565(front, config->width, config->height, true) ||
        (back && (!sf_lcdc_valid_rgb565(back, config->width, config->height, true) ||
                  overlap(front, frame, back, frame)))) {
        return false;
    }
    /* SF32LB57 stores intermediate ARGB8888 rows even with RGB565 input.
     * Keep the two internal SRAM lines separate from both frames. */
    size_t bytes = config->width * sizeof(uint32_t);
    for (unsigned i = 0; i < 2; ++i) {
        const uint32_t *line = config->lines[i];
        if (((uintptr_t)line >> 28) != 2 || ((uintptr_t)line & 63u) ||
            !sf_mem_master_accessible(SF_MEM_MASTER_LCDC, line, bytes, true) ||
            overlap(front, frame, line, bytes) || (back && overlap(back, frame, line, bytes))) {
            return false;
        }
    }
    return !overlap(config->lines[0], bytes, config->lines[1], bytes);
}

static bool timing_valid(const sf_lcdc_dpi_config_t *config)
{
    /* The line marker is at line 1. Pulse widths and porches are 12-bit. */
    return config->clock_hz && config->height >= 2 && config->hsync && config->vsync &&
           (config->hsync | config->hbp | config->hfp | config->vsync | config->vbp |
            config->vfp) <= 4095;
}

static void start_scanout(sf_lcdc_dpi_handle_t dpi)
{
    LCD_IF_TypeDef *regs = dpi->regs;
    const sf_lcdc_dpi_config_t *config = &dpi->config;
    ll_lcdc_set_interface_mode(regs, LL_LCDC_IF_MODE_DPI);
    ll_lcdc_set_output_format(regs, 2, LL_LCDC_OUT_FMT_RGB888, LL_LCDC_OUT_FMT_RGB888, 0);
    ll_lcdc_dpi_set_timing(regs, config->hsync, config->hbp, config->hfp, config->vsync,
                           config->vbp, config->vfp);
    ll_lcdc_dpi_set_active_size(regs, config->width, config->height);
    ll_lcdc_set_intf_clk_div(regs, 1);
    ll_lcdc_set_intf_clk_div2p5(regs, dpi->fractional);
    ll_lcdc_set_intf_clk_div_update(regs);
    ll_lcdc_dpi_set_clock_polarity(regs, dpi->pclk, config->invert_pclk, config->invert_de,
                                   config->invert_vsync, config->invert_hsync, 1, 0);
    ll_lcdc_line_buf0_set_addr(regs, (uintptr_t)config->lines[0]);
    ll_lcdc_line_buf1_set_addr(regs, (uintptr_t)config->lines[1]);
    ll_lcdc_clear_canvas_bg_lb_bypass(regs);
    sf_lcdc_layer_rgb565(config->pixels, config->width, config->height);
    ll_lcdc_dpi_enable(regs);
}

sf_err_t sf_lcdc_dpi_open(const sf_lcdc_controller_t *controller,
                          const sf_lcdc_dpi_config_t *config, sf_lcdc_dpi_handle_t *out)
{
    if (!controller || !config || !out || !timing_valid(config) || !buffers_valid(config)) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_lcdc_claim(controller);
    if (err != SF_OK) {
        return err;
    }
    (void)sf_lcdc_lock(); /* Free, because no handle is out yet. */
    err = sf_clock_attach(&clock);
    if (err != SF_OK) {
        sf_lcdc_release();
        return err;
    }
    uint32_t sys = sf_clock_get_hz(SF_CLOCK_SYS);
    uint32_t divisor = sys / config->clock_hz;
    /* DPI needs a pixel divider of at least 2. SYSCLK / 2.5 followed by
     * an even divider produces e.g. 48 MHz at the 240 MHz speed point. */
    bool fractional = divisor % 5 == 0;
    uint32_t pclk = fractional ? (divisor / 5) * 2 : divisor;
    if (sys % config->clock_hz || pclk < 2 || pclk > 255) {
        sf_clock_detach(&clock);
        sf_lcdc_release();
        return SF_ERR_NOT_SUPPORTED;
    }

    uint32_t columns = config->hsync + config->hbp + config->width + config->hfp;
    uint32_t rows = config->vsync + config->vbp + config->height + config->vfp;
    /* Each polling iteration costs several cycles. Allow two whole scans. */
    uint64_t polls = (uint64_t)columns * rows * divisor / 2 + 256;
    output = (struct sf_lcdc_dpi){
        .regs = controller->regs,
        .config = *config,
        .polls = polls > UINT32_MAX ? UINT32_MAX : (uint32_t)polls,
        .frame_ms = columns * rows / (config->clock_hz / 1000) + 1,
        .pclk = pclk,
        .fractional = fractional,
    };
    start_scanout(&output);
    sf_lcdc_unlock();
    *out = &output;
    return SF_OK;
}

static sf_err_t lock_idle(sf_lcdc_dpi_handle_t dpi)
{
    if (dpi != &output) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = dpi->regs ? sf_lcdc_lock() : SF_ERR_INVALID_STATE;
    if (err == SF_OK && dpi->state != IDLE) {
        sf_lcdc_unlock();
        return SF_ERR_BUSY;
    }
    return err;
}

static sf_err_t progress(sf_lcdc_dpi_handle_t dpi)
{
    uint32_t events = READ_BIT(dpi->regs->IRQ, EVENTS);
    if (!events) {
        return SF_ERR_BUSY;
    }
    ll_lcdc_clear_interrupt_status(dpi->regs, events);
    if (events & ERROR_EVENTS) {
        return SF_ERR_IO;
    }
    return --dpi->markers ? SF_ERR_BUSY : SF_OK;
}

static void disarm(sf_lcdc_dpi_handle_t dpi)
{
    ll_lcdc_disable_interrupt(dpi->regs, INTERRUPTS);
    sf_lcdc_irq_disable();
}

static void complete(sf_lcdc_dpi_handle_t dpi, sf_err_t err)
{
    sf_display_done_t done = dpi->done;
    void *user = dpi->user;
    if (err == SF_OK) {
        uint16_t *previous = dpi->config.pixels;
        dpi->config.pixels = dpi->config.pixels2;
        dpi->config.pixels2 = previous;
    } else {
        /* A failed flip may already have latched the new address. Stop all
         * fetches and restore the known front before returning the back. */
        ll_lcdc_dpi_disable(dpi->regs);
        sf_lcdc_reset();
        start_scanout(dpi);
    }
    __DSB();
    dpi->user = NULL;
    dpi->done = NULL;
    dpi->state = IDLE;
    done(user, err);
}

static void dpi_irq(void)
{
    sf_err_t err = progress(&output);
    if (err != SF_ERR_BUSY) {
        disarm(&output);
        if (output.state == PRESENTING) {
            complete(&output, err);
        } else {
            output.result = err; /* The waiting task completes the flip. */
        }
        sf_sem_give(&sf_lcdc_wakeup);
    }
}

/* wait_frame reads the raw flags itself. Mask the source and wake it. */
static void frame_irq(void)
{
    disarm(&output);
    sf_sem_give(&sf_lcdc_wakeup);
}

/* Sleep until the armed interrupt fires. Allow every expected scan plus one. */
static void sleep_frames(sf_lcdc_dpi_handle_t dpi, uint32_t frames)
{
    if (sf_sem_can_block()) {
        (void)sf_sem_take(&sf_lcdc_wakeup, dpi->frame_ms * (frames + 1) + 10);
    }
}

static sf_err_t present(void *context, void *pixels, sf_display_done_t done, void *user)
{
    sf_lcdc_dpi_handle_t dpi = context;
    if (!pixels || !done) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock_idle(dpi);
    if (err != SF_OK) {
        return err;
    }
    if (pixels != dpi->config.pixels2) {
        sf_lcdc_unlock();
        return SF_ERR_INVALID_ARG;
    }

    if (sf_sem_can_block()) {
        (void)sf_sem_take(&sf_lcdc_wakeup, 0);
    }
    /* The next line-1 marker may belong to a frame already fetching the
     * previous source. Two fresh markers span at least one full frame. */
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    dpi->done = done;
    dpi->user = user;
    dpi->markers = 2;
    dpi->state = PRESENTING;
    __DSB();
    ll_lcdc_layer_set_src(dpi->regs, 0, (uintptr_t)pixels);
    __DSB();
    ll_lcdc_clear_interrupt_status(dpi->regs, LCD_IF_IRQ_DPIL_INTR_RAW_STAT);
    sf_lcdc_irq_enable(dpi_irq);
    ll_lcdc_enable_interrupt(dpi->regs, INTERRUPTS);
    __set_PRIMASK(mask);
    sf_lcdc_unlock();
    return SF_OK;
}

static sf_err_t wait_present(void *context)
{
    sf_lcdc_dpi_handle_t dpi = context;
    if (dpi != &output) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR() || !dpi->regs) {
        return SF_ERR_INVALID_STATE;
    }

    /* Take over completion from the IRQ. The in-flight state excludes
     * concurrent operations, even when another caller holds the port mutex
     * briefly while checking for a busy controller. No other flip can start
     * and consume the wake-up until this task completes the present one. */
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    if (dpi->state != PRESENTING) {
        sf_err_t err = dpi->state == IDLE ? SF_OK : SF_ERR_BUSY;
        __set_PRIMASK(mask);
        return err;
    }
    dpi->state = DRAINING;
    dpi->result = SF_ERR_BUSY;
    __set_PRIMASK(mask);

    /* The IRQ keeps counting markers during the sleep. Poll for the rest. */
    sleep_frames(dpi, 2);
    disarm(dpi);
    sf_err_t err = dpi->result;
    for (uint32_t i = 0; err == SF_ERR_BUSY && i < dpi->polls; ++i) {
        err = progress(dpi);
    }
    if (err == SF_ERR_BUSY) {
        err = SF_ERR_TIMEOUT;
    }
    complete(dpi, err);
    return err;
}

sf_display_t sf_lcdc_dpi_display(sf_lcdc_dpi_handle_t dpi)
{
    if (lock_idle(dpi) != SF_OK) {
        return (sf_display_t){0};
    }
    const sf_lcdc_dpi_config_t *config = &dpi->config;
    sf_display_t display = {
        .width = config->width,
        .height = config->height,
        .format = SF_PIXEL_RGB565,
        .mode = SF_DISPLAY_FRAMEBUFFER,
        .context = dpi,
        .wait = config->pixels2 ? wait_present : NULL,
        .framebuffer =
            {
                .pixels = config->pixels,
                .pixels2 = config->pixels2,
                .stride = config->width * sizeof(uint16_t),
                .present = config->pixels2 ? present : NULL,
            },
    };
    sf_lcdc_unlock();
    return display;
}

sf_err_t sf_lcdc_dpi_wait_frame(sf_lcdc_dpi_handle_t dpi)
{
    sf_err_t err = lock_idle(dpi);
    if (err != SF_OK) {
        return err;
    }
    /* Observe the next line marker, retaining errors from previous scans. */
    ll_lcdc_clear_interrupt_status(dpi->regs, LCD_IF_IRQ_DPIL_INTR_RAW_STAT);
    if (sf_sem_can_block()) {
        (void)sf_sem_take(&sf_lcdc_wakeup, 0);
        uint32_t mask = __get_PRIMASK();
        __disable_irq();
        sf_lcdc_irq_enable(frame_irq);
        ll_lcdc_enable_interrupt(dpi->regs, INTERRUPTS);
        __set_PRIMASK(mask);
        /* An event that latched before its source was unmasked needs no sleep. */
        if (!READ_BIT(dpi->regs->IRQ, EVENTS)) {
            sleep_frames(dpi, 1);
        }
        __disable_irq();
        disarm(dpi);
        __set_PRIMASK(mask);
    }
    err = SF_ERR_TIMEOUT;
    for (uint32_t i = 0; i < dpi->polls; ++i) {
        uint32_t events = READ_BIT(dpi->regs->IRQ, EVENTS);
        if (events) {
            ll_lcdc_clear_interrupt_status(dpi->regs, events);
            err = events & ERROR_EVENTS ? SF_ERR_IO : SF_OK;
            break;
        }
    }
    sf_lcdc_unlock();
    return err;
}

sf_err_t sf_lcdc_dpi_close(sf_lcdc_dpi_handle_t dpi)
{
    sf_err_t err = lock_idle(dpi);
    if (err != SF_OK) {
        return err;
    }
    ll_lcdc_dpi_disable(dpi->regs);
    for (uint32_t i = 0; i < dpi->polls; ++i) {
        if (!ll_lcdc_dpi_is_running(dpi->regs) && !ll_lcdc_is_busy(dpi->regs)) {
            break;
        }
    }
    /* Reset the module even if transmission stalls, before releasing buffers. */
    dpi->regs = NULL;
    sf_clock_detach(&clock);
    sf_lcdc_release();
    return SF_OK;
}
