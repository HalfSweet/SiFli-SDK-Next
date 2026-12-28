#include "components/pdm/internal.h"
#include "components/clock/clock.h"

sf_err_t sf_pdm_open(const sf_pdm_controller_t *controller, const sf_pdm_config_t *config,
                     sf_pdm_handle_t *out)
{
    if (!controller || !config || !out || !config->sample_rate_hz ||
        (unsigned)config->channels > SF_PDM_STEREO) {
        return SF_ERR_INVALID_ARG;
    }
    uint32_t rate = config->sample_rate_hz;
    if (rate != 8000 && rate != 16000 && rate != 32000 && rate != 48000) {
        return SF_ERR_NOT_SUPPORTED;
    }
    sf_pdm_handle_t mic = controller->mic;
    sf_err_t err = sf_audio_claim(&mic->port, controller->number, controller->gate);
    if (err != SF_OK) {
        return err;
    }
    mic->regs = controller->regs;
    mic->config = *config;
    mic->gain_l = mic->gain_r = 0x26;
    *out = mic;
    return SF_OK;
}

sf_err_t sf_pdm_set_gain(sf_pdm_handle_t mic, unsigned left, unsigned right)
{
    if (!mic || left > 127 || right > 127) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_audio_lock(&mic->port);
    if (err == SF_OK) {
        mic->gain_l = left;
        mic->gain_r = right;
        sf_audio_unlock(&mic->port);
    }
    return err;
}

static void start(sf_pdm_handle_t mic)
{
    PDM_TypeDef *regs = mic->regs;
    sf_pdm_channels_t channels = mic->config.channels;
    /* Start each burst from an empty FIFO with no stale samples or flags. */
    sf_audio_reset(&mic->port);
    ll_pdm_mask_dma_l(regs);
    ll_pdm_mask_dma_r(regs);
    ll_pdm_mask_it_overflow_l(regs);
    ll_pdm_mask_it_overflow_r(regs);
    ll_pdm_select_clock(regs, 0);
    sf_pdm_configure_filters(regs, mic->config.sample_rate_hz);
    ll_pdm_hpf_enable(regs);
    ll_pdm_set_hpf_coeff(regs, 7);
    ll_pdm_hpf_release_reset(regs);
    ll_pdm_set_pga_gain_l(regs, mic->gain_l);
    ll_pdm_set_pga_gain_r(regs, mic->gain_r);
    ll_pdm_set_byte_trunc(regs, 1); /* Two 16-bit samples in every FIFO word. */
    if (channels != SF_PDM_RIGHT) {
        ll_pdm_enable_left(regs);
    }
    if (channels != SF_PDM_LEFT) {
        ll_pdm_enable_right(regs);
    }
    if (channels == SF_PDM_STEREO) {
        ll_pdm_enable_stereo(regs);
        ll_pdm_fifo_combine_enable(regs);
    } else {
        ll_pdm_fifo_combine_disable(regs);
    }
    ll_pdm_enable(regs);
}

sf_err_t sf_pdm_read(sf_pdm_handle_t mic, int16_t *samples, size_t count)
{
    if (!mic || !samples || !count || count % 2 || count > SIZE_MAX / sizeof(*samples)) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_audio_lock(&mic->port);
    if (err != SF_OK) {
        return err;
    }
    PDM_TypeDef *regs = mic->regs;
    bool right = mic->config.channels == SF_PDM_RIGHT;
    uint32_t empty = right ? PDM_FIFO_ST_EMPTY_R : PDM_FIFO_ST_EMPTY_L;
    start(mic);
    for (size_t i = 0; i < count; i += 2) {
        uint32_t polls = SF_CLOCK_HCLK_MAX_HZ / 1460; /* At least 2 ms at any HCLK. */
        while (regs->FIFO_ST & empty) {
            if (!--polls) {
                err = SF_ERR_TIMEOUT;
                break;
            }
        }
        if (regs->INT_ST & (PDM_INT_ST_OVERFLOW_L | PDM_INT_ST_OVERFLOW_R)) {
            err = SF_ERR_IO;
        }
        if (err != SF_OK) {
            break;
        }
        uint32_t word = right ? ll_pdm_read_data_r(regs) : ll_pdm_read_data_l(regs);
        samples[i] = (int16_t)word;
        samples[i + 1] = (int16_t)(word >> 16);
    }
    ll_pdm_disable(regs);
    sf_audio_unlock(&mic->port);
    return err;
}

sf_err_t sf_pdm_close(sf_pdm_handle_t mic)
{
    if (!mic) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_audio_lock(&mic->port);
    if (err == SF_OK) {
        sf_audio_reset(&mic->port);
        sf_audio_unlock(&mic->port);
        sf_audio_release(&mic->port);
    }
    return err;
}
