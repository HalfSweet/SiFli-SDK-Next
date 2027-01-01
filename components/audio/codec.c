#include "components/audio/codec.h"
#include "components/audcodec/audcodec.h"
#include "components/audprc/audprc.h"

struct sf_audio_codec {
    sf_audio_codec_config_t config;
    sf_audcodec_handle_t analog;
    sf_audprc_handle_t digital;
    sf_audio_sink_t sink;
    sf_audio_source_t source;
    sf_audio_render_t render;
    void *render_user;
    sf_audio_capture_t capture;
    void *capture_user;
    bool open;
    bool silenced; /* By a gain below the range of the output. */
};

static struct sf_audio_codec state;

static bool matches(const struct sf_audio_codec *codec, const sf_audio_format_t *format)
{
    return format->rate_hz == codec->config.rate_hz && format->channels == 1;
}

static void on_playback(void *user, int16_t *pcm, size_t samples)
{
    struct sf_audio_codec *codec = user;
    codec->render(codec->render_user, pcm, samples);
}

static void on_capture(void *user, int16_t *pcm, size_t samples)
{
    struct sf_audio_codec *codec = user;
    codec->capture(codec->capture_user, pcm, samples);
}

static sf_err_t start_sink(void *context, const sf_audio_format_t *format, sf_audio_render_t render,
                           void *user)
{
    struct sf_audio_codec *codec = context;
    if (!matches(codec, format)) {
        return SF_ERR_NOT_SUPPORTED;
    }
    codec->render = render;
    codec->render_user = user;
    const sf_audprc_stream_t stream = {codec->config.playback, codec->config.playback_samples,
                                       on_playback, codec};
    sf_err_t err = sf_audprc_start_playback(codec->digital, &stream);
    if (err == SF_OK && !codec->silenced) {
        err = sf_audcodec_mute_dac(codec->analog, false);
    }
    return err;
}

static sf_err_t stop_sink(void *context)
{
    struct sf_audio_codec *codec = context;
    sf_err_t err = sf_audcodec_mute_dac(codec->analog, true);
    return err == SF_OK ? sf_audprc_stop_playback(codec->digital) : err;
}

static sf_err_t set_gain(void *context, int16_t gain)
{
    struct sf_audio_codec *codec = context;
    codec->silenced = gain < -3600;
    if (codec->silenced) {
        return sf_audcodec_mute_dac(codec->analog, true);
    }
    sf_err_t err = sf_audcodec_set_dac_gain(codec->analog, gain > 0 ? 0 : gain);
    return err == SF_OK ? sf_audcodec_mute_dac(codec->analog, false) : err;
}

static sf_err_t start_source(void *context, const sf_audio_format_t *format,
                             sf_audio_capture_t capture, void *user)
{
    struct sf_audio_codec *codec = context;
    if (!matches(codec, format)) {
        return SF_ERR_NOT_SUPPORTED;
    }
    codec->capture = capture;
    codec->capture_user = user;
    const sf_audprc_stream_t stream = {codec->config.capture, codec->config.capture_samples,
                                       on_capture, codec};
    return sf_audprc_start_capture(codec->digital, &stream);
}

static sf_err_t stop_source(void *context)
{
    struct sf_audio_codec *codec = context;
    return sf_audprc_stop_capture(codec->digital);
}

sf_err_t sf_audio_codec_open(const sf_audio_codec_config_t *config, sf_audio_codec_handle_t *out)
{
    if (!config || !out || (!config->playback && !config->capture)) {
        return SF_ERR_INVALID_ARG;
    }
    struct sf_audio_codec *codec = &state;
    if (codec->open) {
        return SF_ERR_BUSY;
    }
    const sf_audcodec_config_t analog = {
        .sample_rate_hz = config->rate_hz,
        .dac = config->playback != NULL,
        .adc = config->capture != NULL,
    };
    sf_err_t err = sf_audcodec_open(&sf_audcodec, &analog, &codec->analog);
    if (err != SF_OK) {
        return err;
    }
    err = sf_audprc_open(&sf_audprc, config->rate_hz, &codec->digital);
    if (err != SF_OK) {
        (void)sf_audcodec_close(codec->analog);
        return err;
    }
    codec->config = *config;
    /* DMA plays a period that was rendered after the other half of the ring. */
    codec->sink = (sf_audio_sink_t){codec, start_sink, stop_sink, set_gain, 2};
    codec->source = (sf_audio_source_t){codec, start_source, stop_source};
    codec->silenced = false;
    codec->open = true;
    *out = codec;
    return SF_OK;
}

const sf_audio_sink_t *sf_audio_codec_sink(sf_audio_codec_handle_t codec)
{
    return codec && codec->open && codec->config.playback ? &codec->sink : NULL;
}

const sf_audio_source_t *sf_audio_codec_source(sf_audio_codec_handle_t codec)
{
    return codec && codec->open && codec->config.capture ? &codec->source : NULL;
}

sf_err_t sf_audio_codec_set_equalizer(sf_audio_codec_handle_t codec, const uint32_t *words,
                                      size_t stages)
{
    if (!codec || !codec->open || !codec->config.playback) {
        return SF_ERR_INVALID_STATE;
    }
    return sf_audprc_set_equalizer(codec->digital, words, stages);
}

sf_err_t sf_audio_codec_set_mic_gain(sf_audio_codec_handle_t codec, int16_t gain)
{
    if (!codec || !codec->open || !codec->config.capture) {
        return SF_ERR_INVALID_STATE;
    }
    return sf_audcodec_set_adc_gain(codec->analog, gain);
}

uint32_t sf_audio_codec_restarts(sf_audio_codec_handle_t codec)
{
    return codec && codec->open ? sf_audprc_restarts(codec->digital) : 0;
}

sf_err_t sf_audio_codec_close(sf_audio_codec_handle_t codec)
{
    if (!codec || !codec->open) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err = sf_audprc_close(codec->digital);
    if (err == SF_OK) {
        err = sf_audcodec_close(codec->analog);
        codec->open = false;
    }
    return err;
}
