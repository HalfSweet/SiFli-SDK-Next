#include "components/audprc/audprc.h"
#include "components/audio/port.h"
#include "components/clock/clock.h"
#include "components/dma/dma.h"
#include "components/runtime/time.h"
#include "ll_audprc.h"
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* The coefficient registers of the equalizer end the register block. */
enum {
    EQ_STAGES = (offsetof(AUDPRC_TypeDef, RESERVED_IN) - offsetof(AUDPRC_TypeDef, DAC_EQ_CFG0)) /
        (SF_AUDPRC_EQ_WORDS * sizeof(uint32_t)),
    EQ_BOTH_SIDES = 3,
    EQ_CLEAR_MS = 20,
};
_Static_assert(EQ_STAGES <= AUDPRC_DAC_PATH_CFG1_EQ_STAGE >> AUDPRC_DAC_PATH_CFG1_EQ_STAGE_Pos,
               "the stage count must fit its field");

typedef struct {
    sf_audprc_stream_t stream;
    sf_dma_channel_t channel;
    volatile uint32_t restarts;
    bool capture;
    bool running;
} direction_t;

struct sf_audprc_controller {
    sf_audprc_handle_t prc;
};

struct sf_audprc {
    sf_audio_port_t port;
    direction_t playback, capture;
    uint32_t equalizer[EQ_STAGES * SF_AUDPRC_EQ_WORDS];
    size_t stages;
};

static struct sf_audprc state = {.capture.capture = true};
const sf_audprc_controller_t sf_audprc = {&state};

/* Sources of the two-input adders in the playback path. */
enum { FROM_TX0 = 0, NOTHING = 5, UNITY = 6 /* Rough volume, 0 dB. */ };

static void on_dma(sf_dma_event_t event, void *user);

static sf_err_t arm(direction_t *dir)
{
    size_t bytes = dir->stream.samples * sizeof(int16_t);
    return dir->capture ? sf_dma_rx_async(dir->channel, dir->stream.ring, bytes, true, on_dma, dir)
                        : sf_dma_tx_async(dir->channel, dir->stream.ring, bytes, true, on_dma, dir);
}

static void on_dma(sf_dma_event_t event, void *user)
{
    direction_t *dir = user;
    if (event == SF_DMA_ERROR) {
        /* DMA stops a ring whose interrupt came later than one period, because
         * that half is in use again. Start over at the first sample, with silence
         * in place of what was played before. */
        dir->restarts = dir->restarts + 1;
        if (!dir->capture) {
            memset(dir->stream.ring, 0, dir->stream.samples * sizeof(int16_t));
        }
        (void)arm(dir);
        return;
    }
    size_t half = dir->stream.samples / 2;
    dir->stream.period(dir->stream.user, dir->stream.ring + (event == SF_DMA_FULL ? half : 0),
                       half);
}

sf_err_t sf_audprc_open(const sf_audprc_controller_t *controller, uint32_t sample_rate_hz,
                        sf_audprc_handle_t *out)
{
    if (!controller || !out || !sample_rate_hz) {
        return SF_ERR_INVALID_ARG;
    }
    /* The codec needs a source that is a thousand times one of its rates. */
    bool pll = sample_rate_hz % 11025u == 0;
    uint32_t source = pll ? 44100000u : 48000000u;
    uint32_t divider = source / sample_rate_hz;
    if (source % sample_rate_hz || divider % 500 || divider < 1000 || divider > 6000) {
        return SF_ERR_NOT_SUPPORTED;
    }
    sf_audprc_handle_t prc = controller->prc;
    sf_err_t err = sf_audio_claim(&prc->port, 1, SF_GATE_AUDPRC);
    if (err != SF_OK) {
        return err;
    }
    sf_audio_reset(&prc->port);
    AUDPRC_TypeDef *regs = hwp_audprc;
    ll_audprc_set_clock_div(regs, 3);
    ll_audprc_auto_gate_enable(regs);
    ll_audprc_set_stb_clk_sel(regs, pll);
    ll_audprc_set_dac_stb_div(regs, divider);
    ll_audprc_set_adc_stb_div(regs, divider);
    prc->playback.running = prc->capture.running = false;
    prc->playback.restarts = prc->capture.restarts = 0;
    prc->stages = 0;
    *out = prc;
    return SF_OK;
}

/* Channel 0 alone feeds both sides of the codec at 0 dB. The equalizer is
 * bypassed, and there is no rate conversion. */
static void route_playback(AUDPRC_TypeDef *regs)
{
    ll_audprc_dac_set_path_cfg0(regs, UNITY << AUDPRC_DAC_PATH_CFG0_ROUGH_VOL_L_Pos |
                                          UNITY << AUDPRC_DAC_PATH_CFG0_ROUGH_VOL_R_Pos |
                                          FROM_TX0 << AUDPRC_DAC_PATH_CFG0_MIXLSRC0_Pos |
                                          NOTHING << AUDPRC_DAC_PATH_CFG0_MIXLSRC1_Pos |
                                          FROM_TX0 << AUDPRC_DAC_PATH_CFG0_MIXRSRC0_Pos |
                                          NOTHING << AUDPRC_DAC_PATH_CFG0_MIXRSRC1_Pos);
    const uint32_t mux = FROM_TX0 << AUDPRC_DAC_PATH_CFG1_MUXLSRC0_Pos |
                         NOTHING << AUDPRC_DAC_PATH_CFG1_MUXLSRC1_Pos |
                         FROM_TX0 << AUDPRC_DAC_PATH_CFG1_MUXRSRC0_Pos |
                         NOTHING << AUDPRC_DAC_PATH_CFG1_MUXRSRC1_Pos;
    /* Empty the filters of the rate converter. The register is written as a
     * whole, which leaves its status bits alone. */
#ifdef AUDPRC_DAC_PATH_CFG1_SRC_CH_CLR
    ll_audprc_dac_set_path_cfg1(regs, mux | AUDPRC_DAC_PATH_CFG1_SRC_CH_CLR);
    /* Either channel reports the end. Bounded far beyond the few sample clocks
     * that it takes. */
    for (uint32_t left = SF_CLOCK_HCLK_MAX_HZ / 4000; left; --left) {
        if (ll_audprc_dac_is_src_ch_clear_done(regs)) {
            break;
        }
    }
#else
    ll_audprc_dac_set_path_cfg1(regs, mux | AUDPRC_DAC_PATH_CFG1_SRC_CLR);
#endif
    ll_audprc_dac_set_path_cfg1(regs, mux);
    ll_audprc_dac_set_src_sinc(regs, 0, 0);
}

/* Follows the routing, in the steps of the vendor driver: the filters are
 * cleared and the coefficients written while the clock of the idle path is not
 * gated. */
static sf_err_t equalize(const struct sf_audprc *prc, AUDPRC_TypeDef *regs)
{
    if (!prc->stages) {
        return SF_OK;
    }
    ll_audprc_auto_gate_disable(regs);
    ll_audprc_dac_eq_clear(regs);
    /* The vendor driver waits for this flag without a limit. */
    uint32_t left = EQ_CLEAR_MS;
    while (!ll_audprc_dac_is_eq_clear_done(regs) && left) {
        sf_sleep_ms(1);
        --left;
    }
    bool cleared = ll_audprc_dac_is_eq_clear_done(regs);
    ll_audprc_dac_eq_clear_release(regs);
    if (cleared) {
        ll_audprc_dac_set_eq_stage(regs, prc->stages);
        ll_audprc_dac_set_eq_ch_en(regs, EQ_BOTH_SIDES);
        for (size_t i = 0; i < prc->stages * SF_AUDPRC_EQ_WORDS; ++i) {
            ll_audprc_dac_set_eq_coef(regs, i, prc->equalizer[i]);
        }
    }
    ll_audprc_auto_gate_enable(regs);
    return cleared ? SF_OK : SF_ERR_TIMEOUT;
}

/* 16-bit mono. A masked channel holds its DMA request back. */
static void configure(AUDPRC_TypeDef *regs, bool capture, bool masked)
{
    if (capture) {
        ll_audprc_rx_channel_config(regs, 0, 0, 0, masked);
    } else {
        ll_audprc_tx_channel_config(regs, 0, 0, 0, masked);
    }
}

static void enable_channel(AUDPRC_TypeDef *regs, bool capture, bool on)
{
    if (!on && capture) {
        ll_audprc_rx_channel_disable(regs, 0);
    } else if (!on) {
        ll_audprc_tx_channel_disable(regs, 0);
    } else if (capture) {
        ll_audprc_rx_channel_enable(regs, 0);
    } else {
        ll_audprc_tx_channel_enable(regs, 0);
    }
}

static void enable_path(AUDPRC_TypeDef *regs, bool capture, bool on)
{
    if (!on && capture) {
        ll_audprc_adc_path_disable(regs);
    } else if (!on) {
        ll_audprc_dac_path_disable(regs);
    } else if (capture) {
        ll_audprc_adc_path_enable(regs);
    } else {
        ll_audprc_dac_path_enable(regs);
    }
}

static sf_err_t start(sf_audprc_handle_t prc, direction_t *dir, const sf_audprc_stream_t *stream)
{
    if (!prc || !stream || !stream->ring || !stream->period || !stream->samples ||
        stream->samples % 4 || stream->samples > SF_DMA_MAX_SIZE / sizeof(int16_t)) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_audio_lock(&prc->port);
    if (err != SF_OK) {
        return err;
    }
    if (dir->running) {
        sf_audio_unlock(&prc->port);
        return SF_ERR_BUSY;
    }
    AUDPRC_TypeDef *regs = hwp_audprc;
    err = sf_dma_acquire(dir->capture ? SF_DMA_AUDPRC_RX0 : SF_DMA_AUDPRC_TX0, &dir->channel);
    if (err == SF_OK) {
        dir->stream = *stream;
        if (dir->capture) {
            /* From the codec, both channels at 0 dB. */
            ll_audprc_adc_set_path_cfg0(regs, UNITY | UNITY << 8);
        } else {
            memset(stream->ring, 0, stream->samples * sizeof(int16_t));
            route_playback(regs);
            err = equalize(prc, regs);
        }
        if (err == SF_OK) {
            /* Hold the request back until DMA is armed. */
            configure(regs, dir->capture, true);
            enable_path(regs, dir->capture, true);
            err = arm(dir);
        }
        if (err == SF_OK) {
            configure(regs, dir->capture, false);
            enable_channel(regs, dir->capture, true);
            ll_audprc_enable(regs);
            dir->running = true;
        } else {
            enable_path(regs, dir->capture, false);
            configure(regs, dir->capture, false);
            (void)sf_dma_release(dir->channel);
        }
    }
    sf_audio_unlock(&prc->port);
    return err;
}

static sf_err_t stop(sf_audprc_handle_t prc, direction_t *dir)
{
    if (!prc) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_audio_lock(&prc->port);
    if (err != SF_OK) {
        return err;
    }
    if (!dir->running) {
        sf_audio_unlock(&prc->port);
        return SF_ERR_INVALID_STATE;
    }
    AUDPRC_TypeDef *regs = hwp_audprc;
    (void)sf_dma_cancel(dir->channel);
    enable_channel(regs, dir->capture, false);
    enable_path(regs, dir->capture, false);
    err = sf_dma_release(dir->channel);
    dir->running = false;
    if (!prc->playback.running && !prc->capture.running) {
        ll_audprc_disable(regs);
        /* Empty the paths, or the next start plays what they still hold. */
        ll_audprc_reset(regs);
        ll_audprc_release_reset(regs);
    }
    sf_audio_unlock(&prc->port);
    return err;
}

sf_err_t sf_audprc_start_playback(sf_audprc_handle_t prc, const sf_audprc_stream_t *stream)
{
    return start(prc, prc ? &prc->playback : NULL, stream);
}

sf_err_t sf_audprc_start_capture(sf_audprc_handle_t prc, const sf_audprc_stream_t *stream)
{
    return start(prc, prc ? &prc->capture : NULL, stream);
}

sf_err_t sf_audprc_stop_playback(sf_audprc_handle_t prc)
{
    return stop(prc, prc ? &prc->playback : NULL);
}

sf_err_t sf_audprc_stop_capture(sf_audprc_handle_t prc)
{
    return stop(prc, prc ? &prc->capture : NULL);
}

sf_err_t sf_audprc_set_equalizer(sf_audprc_handle_t prc, const uint32_t *words, size_t stages)
{
    if (!prc || stages > EQ_STAGES || (stages && !words)) {
        return SF_ERR_INVALID_ARG;
    }
    size_t count = stages * SF_AUDPRC_EQ_WORDS;
    for (size_t i = 0; i < count; ++i) {
        if (words[i] > AUDPRC_DAC_EQ_CFG0_COEF) {
            return SF_ERR_INVALID_ARG;
        }
    }
    sf_err_t err = sf_audio_lock(&prc->port);
    if (err != SF_OK) {
        return err;
    }
    if (prc->playback.running) {
        err = SF_ERR_BUSY;
    } else {
        for (size_t i = 0; i < count; ++i) {
            prc->equalizer[i] = words[i];
        }
        prc->stages = stages;
    }
    sf_audio_unlock(&prc->port);
    return err;
}

uint32_t sf_audprc_restarts(sf_audprc_handle_t prc)
{
    return prc ? prc->playback.restarts + prc->capture.restarts : 0;
}

sf_err_t sf_audprc_close(sf_audprc_handle_t prc)
{
    if (!prc) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_audio_lock(&prc->port);
    if (err != SF_OK) {
        return err;
    }
    if (prc->playback.running || prc->capture.running) {
        sf_audio_unlock(&prc->port);
        return SF_ERR_BUSY;
    }
    sf_audio_reset(&prc->port);
    sf_audio_unlock(&prc->port);
    sf_audio_release(&prc->port);
    return SF_OK;
}
