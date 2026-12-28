#include "components/i2s/internal.h"
#include "components/clock/clock.h"

/* FIFO_STATUS packs the RX and TX status nibbles into one byte. */
enum { RX_EMPTY = 1u << 2, TX_EMPTY = 1u << 6, TX_FULL = 1u << 7 };

sf_err_t sf_i2s_open(const sf_i2s_controller_t *controller, const sf_i2s_config_t *config,
                     sf_i2s_handle_t *out)
{
    if (!controller || !config || !out || !config->sample_rate_hz ||
        (unsigned)config->clock > SF_I2S_CLOCK_AUDIO_PLL) {
        return SF_ERR_INVALID_ARG;
    }
    bool pll = config->clock == SF_I2S_CLOCK_AUDIO_PLL;
    uint32_t hz = config->sample_rate_hz;
    bool cd_rate = hz == 11025 || hz == 22050 || hz == 44100;
    if (!(cd_rate && pll) && hz != 8000 && hz != 12000 && hz != 16000 && hz != 24000 &&
        hz != 32000 && hz != 48000) {
        return SF_ERR_NOT_SUPPORTED;
    }
    /* Use half the crystal clock or one eighth of the audio PLL.
     * Accept only exact divisors for both LRCK and BCLK. */
    uint32_t source = pll ? (cd_rate ? 5644800u : 6144000u) : 24000000u;
    uint32_t slot = config->slot_bits ? config->slot_bits : (pll ? 32u : 25u);
    uint32_t lr_div = source / (2 * hz);
    if (slot < 16 || slot > 32 || lr_div % slot || lr_div / slot > 63) {
        return SF_ERR_NOT_SUPPORTED;
    }

    sf_i2s_handle_t stream = controller->stream;
    sf_err_t err = sf_audio_claim(&stream->port, controller->number, controller->gate);
    if (err != SF_OK) {
        return err;
    }
    stream->controller = controller;
    stream->pll = pll;
    stream->slave = config->slave;
    stream->lr_div = lr_div;
    stream->bclk_div = lr_div / slot;
    *out = stream;
    return SF_OK;
}

static I2S_TypeDef *prepare(sf_i2s_handle_t stream)
{
    I2S_TypeDef *regs = stream->controller->regs;
    sf_audio_reset(&stream->port);
    ll_i2s_set_debug_loop(regs, 0, stream->pll, stream->pll ? 8 : 2);
    sf_i2s_select_serial(regs);
    ll_i2s_disable_dma_rx(regs);
    ll_i2s_disable_dma_tx(regs);
    ll_i2s_disable_it_rx_fifo(regs);
    ll_i2s_disable_it_tx_fifo(regs);
    ll_i2s_set_sl_merge(regs, stream->slave ? LL_I2S_SL_MERGE_SHARED : LL_I2S_SL_MERGE_INDEPENDENT);
    if (stream->controller->has_tx) {
        const ll_i2s_tx_timing_config_t timing = {
            .timing = LL_I2S_TIMING_I2S,
            .role = stream->slave ? LL_I2S_SLAVE : LL_I2S_MASTER,
        };
        const ll_i2s_tx_pcm_format_config_t pcm = {.data_width = 16};
        ll_i2s_config_tx_timing(regs, &timing);
        ll_i2s_config_tx_pcm_format(regs, &pcm);
        ll_i2s_set_tx_audio_data_width(regs, 16);
        ll_i2s_set_tx_sample_clk(regs, stream->lr_div * 2);
        ll_i2s_set_tx_lrck_div(regs, stream->lr_div, stream->lr_div);
        ll_i2s_set_tx_bclk_div(regs, stream->bclk_div);
        ll_i2s_set_tx_ch_sel(regs, LL_I2S_RIGHT_CH_SEL_RIGHT, LL_I2S_LEFT_CH_SEL_LEFT);
    }
    return regs;
}

static sf_err_t wait_fifo(I2S_TypeDef *regs, uint32_t mask, uint32_t expected, uint32_t fault)
{
    /* Two status reads take at least eight HCLK cycles, so this is no less than
     * 5 ms at any clock. */
    for (uint32_t left = SF_CLOCK_HCLK_MAX_HZ / 1460; left; --left) {
        uint32_t status = ll_i2s_get_fifo_status(regs);
        if (ll_i2s_get_irq_status(regs) & fault) {
            return SF_ERR_IO;
        }
        if ((status & mask) == expected) {
            return SF_OK;
        }
    }
    return SF_ERR_TIMEOUT;
}

sf_err_t sf_i2s_read(sf_i2s_handle_t stream, sf_i2s_frame_t *frames, size_t count)
{
    if (!stream || !frames || !count || count > SIZE_MAX / sizeof(*frames)) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_audio_lock(&stream->port);
    if (err != SF_OK) {
        return err;
    }
    I2S_TypeDef *regs = prepare(stream);
    /* The duplex blocks use TX timing for master RX. The dedicated
     * SF32LB57 receiver has its own clock generator. */
    bool shared = stream->controller->has_tx;
    const ll_i2s_rx_timing_config_t timing = {
        .timing = LL_I2S_TIMING_I2S,
        .role = shared || stream->slave ? LL_I2S_SLAVE : LL_I2S_MASTER,
    };
    ll_i2s_config_rx_timing(regs, &timing);
    ll_i2s_set_rx_pcm_data_width(regs, 16);
    ll_i2s_set_rx_lrck_div(regs, stream->lr_div, stream->lr_div);
    ll_i2s_set_rx_rs_clk_div(regs, stream->lr_div * 2);
    ll_i2s_set_rx_bclk_div(regs, stream->bclk_div);
    ll_i2s_select_record_src(regs, LL_I2S_RECORD_SRC_I2S_AUDIO);
    /* SF32 HAL encodes 16-bit samples as (data_dw >> 4) & 1. */
    ll_i2s_set_record_format(regs, 1, 0);
    ll_i2s_set_rx_ch_sel(regs, LL_I2S_RIGHT_CH_SEL_RIGHT, LL_I2S_LEFT_CH_SEL_LEFT);
    if (shared) {
        ll_i2s_set_tx_volume(regs, 15);
        ll_i2s_enable_tx(regs, LL_I2S_INTF_I2S);
        ll_i2s_resume_tx(regs);
    }
    ll_i2s_enable_rx(regs, LL_I2S_INTF_I2S);
    ll_i2s_resume_rx(regs);
    for (size_t i = 0; i < count; ++i) {
        err = wait_fifo(regs, RX_EMPTY, 0, I2S_INT_STATUS_RX_FIFO_OVERFLOW);
        if (err != SF_OK) {
            break;
        }
        uint32_t word = ll_i2s_read_rx_data(regs);
        frames[i] = (sf_i2s_frame_t){(int16_t)word, (int16_t)(word >> 16)};
    }
    ll_i2s_disable_rx(regs);
    if (shared) {
        ll_i2s_disable_tx(regs);
    }
    sf_audio_unlock(&stream->port);
    return err;
}

sf_err_t sf_i2s_write(sf_i2s_handle_t stream, const sf_i2s_frame_t *frames, size_t count)
{
    if (!stream || !frames || !count || count > SIZE_MAX / sizeof(*frames)) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_audio_lock(&stream->port);
    if (err != SF_OK) {
        return err;
    }
    if (!stream->controller->has_tx) {
        sf_audio_unlock(&stream->port);
        return SF_ERR_NOT_SUPPORTED;
    }
    I2S_TypeDef *regs = prepare(stream);
    ll_i2s_set_tx_volume(regs, 4); /* Unity gain. */
    ll_i2s_pause_tx(regs);
    ll_i2s_enable_tx(regs, LL_I2S_INTF_I2S);
    for (size_t i = 0; i < count; ++i) {
        err = wait_fifo(regs, TX_FULL, 0, I2S_INT_STATUS_TX_FIFO_UNDERFLOW);
        if (err != SF_OK) {
            break;
        }
        uint32_t word = (uint16_t)frames[i].left | ((uint32_t)(uint16_t)frames[i].right << 16);
        ll_i2s_write_tx_data(regs, word);
        if (i == 0) {
            ll_i2s_resume_tx(regs);
        }
    }
    if (err == SF_OK) {
        err = wait_fifo(regs, TX_EMPTY, TX_EMPTY, I2S_INT_STATUS_TX_FIFO_UNDERFLOW);
    }
    ll_i2s_disable_tx(regs);
    sf_audio_unlock(&stream->port);
    return err;
}

sf_err_t sf_i2s_close(sf_i2s_handle_t stream)
{
    if (!stream) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_audio_lock(&stream->port);
    if (err == SF_OK) {
        sf_audio_reset(&stream->port);
        sf_audio_unlock(&stream->port);
        sf_audio_release(&stream->port);
    }
    return err;
}
