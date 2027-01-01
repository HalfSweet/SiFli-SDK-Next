#include "components/audcodec/audcodec.h"
#include "components/audio/port.h"
#include "components/clock/clock.h"
#include "components/runtime/time.h"
#include "ll_audcodec.h"
#include "ll_pmuc.h"
#include <stddef.h>

/* The sequences and values follow the vendor HAL for a 3.3 V analog supply. */
struct sf_audcodec_controller {
    sf_audcodec_handle_t codec;
};

struct sf_audcodec {
    sf_audio_port_t port;
    sf_audcodec_config_t config;
    int16_t dac_gain, adc_gain;
    bool muted;
};

static struct sf_audcodec state;
const sf_audcodec_controller_t sf_audcodec = {&state};

typedef struct {
    uint16_t rate_hz;
    uint8_t dac_osr;     /* DAC_CFG.OSR_SEL */
    uint8_t dac_divided; /* PLL_CFG4.SEL_CLK_DAC */
    uint8_t adc_div;     /* ADC_CFG.CLK_DIV */
    uint8_t adc_osr;     /* ADC_CFG.OSR_SEL */
    uint8_t adc_divided; /* PLL_CFG6.SEL_CLK_ADC1 and ADC2 */
    uint8_t adc_fsp;     /* ADC1_CFG1.FSP */
} rate_t;

static const rate_t rates[] = {
    {48000, 0, 0, 5, 0, 1, 0},  {32000, 1, 0, 5, 1, 1, 0},  {24000, 5, 1, 10, 0, 0, 2},
    {16000, 4, 0, 10, 1, 0, 2}, {12000, 7, 1, 10, 2, 0, 2}, {8000, 8, 1, 10, 3, 0, 2},
    {44100, 0, 0, 5, 0, 1, 1},  {22050, 5, 1, 5, 2, 1, 1},  {11025, 7, 1, 10, 2, 0, 3},
};

/* Counts of the VCO in a window of 2000 reference cycles at 44.1 MHz. */
enum { CAL_WINDOW = 2000, CAL_TARGET = 1834, LOCK_ATTEMPTS = 8 };

/* Loop filter of the PLL: R3 3, RZ 1, C2 3, CZ 6. */
#define LOOP_FILTER 0x3313u

/* The analog steps need 1 to 100 us. A sleep of one tick may end at once. */
static void settle(void)
{
    sf_sleep_ms(2);
}

static void references_on(AUDCODEC_TypeDef *regs)
{
    /* Bandgap on with its filter and amplifier, VREF 12, microphone VREF 4. Its
     * sampling stays off, which would click. */
    ll_audcodec_bg_set_cfg0(regs, 0x1931);
    ll_audcodec_bg_set_cfg1(regs, 0);
    ll_audcodec_bg_set_cfg2(regs, 0);
    settle();
    ll_audcodec_pll_set_analog_enable(regs, 1);
#ifdef AUDCODEC_PLL_CFG4_DIVB_CLK_DIG
    ll_audcodec_pll_set_icp_sel(regs, 3);
#else
    ll_audcodec_pll_set_icp_sel(regs, 8);
#endif
    ll_audcodec_pll_set_en_dig(regs, 1);
    ll_audcodec_pll_set_en_sdm(regs, 1);
    ll_audcodec_pll_set_en_clk_dig(regs, 1);
#ifdef AUDCODEC_PLL_CFG4_DIVB_CLK_DIG
    /* Set on top of the divider that the reset left, as the vendor HAL does. */
    SET_BIT(regs->PLL_CFG4, 2u << AUDCODEC_PLL_CFG4_DIVB_CLK_DIG_Pos);
#endif
    ll_audcodec_pll_set_cfg1(regs, LOOP_FILTER);
    settle();
    ll_audcodec_bg_set_smpl(regs, 0);
    ll_audcodec_refgen_set_chop_enable(regs, 0);
    ll_audcodec_refgen_set_enable(regs, 1);
    ll_audcodec_refgen_set_lv_mode(regs, 0);
    ll_audcodec_pll_set_chop_clocks(regs, 1, 1);
    sf_sleep_ms(3);
}

/* Count the free-running VCO with one tuning code. Negative on a timeout. */
static int32_t measure(AUDCODEC_TypeDef *regs, uint32_t code)
{
    ll_audcodec_pll_set_fc_vco(regs, code);
    ll_audcodec_pll_set_cal_enable(regs, 1);
    /* The window lasts 42 us. The bound is far beyond it at any HCLK. */
    uint32_t polls = SF_CLOCK_HCLK_MAX_HZ / 400;
    while (!ll_audcodec_pll_is_cal_done(regs) && --polls) {
    }
    int32_t count =
        (int32_t)(ll_audcodec_pll_get_cal_result(regs) >> AUDCODEC_PLL_CAL_RESULT_PLL_CNT_Pos);
    ll_audcodec_pll_set_cal_enable(regs, 0);
    return polls ? count : -1;
}

static int32_t distance(int32_t count)
{
    return count < CAL_TARGET ? CAL_TARGET - count : count - CAL_TARGET;
}

/* Find the tuning code whose open-loop frequency is nearest to 44.1 MHz. */
static sf_err_t tune_vco(AUDCODEC_TypeDef *regs)
{
    ll_audcodec_pll_enable_open_loop(regs);
    ll_audcodec_pll_set_en_lf_vcin(regs, 1);
    ll_audcodec_pll_set_cal_config(regs, (uint32_t)CAL_WINDOW << AUDCODEC_PLL_CAL_CFG_LEN_Pos);
    uint32_t code = 16;
    int32_t count = 0;
    for (uint32_t step = 8; step && count >= 0; step >>= 1) {
        count = measure(regs, code);
        if (count < CAL_TARGET) {
            code += step;
        } else if (count > CAL_TARGET) {
            code -= step;
        }
    }
    /* The search ends at or beside the best code. Compare it with both neighbours. */
    uint32_t best = code;
    int32_t error = INT32_MAX;
    for (uint32_t next = code ? code - 1 : 0; next <= code + 1 && next < 32 && count >= 0; ++next) {
        count = measure(regs, next);
        if (count >= 0 && distance(count) < error) {
            error = distance(count);
            best = next;
        }
    }
    ll_audcodec_pll_set_fc_vco(regs, best);
    ll_audcodec_pll_set_en_lf_vcin(regs, 0);
    ll_audcodec_pll_disable_open_loop(regs);
    return count < 0 ? SF_ERR_TIMEOUT : SF_OK;
}

static sf_err_t lock_pll(AUDCODEC_TypeDef *regs)
{
    for (unsigned attempt = 0; attempt < LOCK_ATTEMPTS; ++attempt) {
        ll_audcodec_pll_release_reset(regs);
        settle();
        /* 44.1 MHz = (FCW + 3 + SDIN / 2^20) * 6 MHz. The update bit rises anew
         * in every attempt. */
        ll_audcodec_pll_set_sdm_update(regs, 0);
        ll_audcodec_pll_set_cfg3(
            regs, (0x5999Au << AUDCODEC_PLL_CFG3_SDIN_Pos) | (4u << AUDCODEC_PLL_CFG3_FCW_Pos) |
                      AUDCODEC_PLL_CFG3_SDMIN_BYPASS | AUDCODEC_PLL_CFG3_EN_SDM);
        ll_audcodec_pll_set_sdm_update(regs, 1);
        ll_audcodec_pll_set_sdmin_bypass(regs, 0);
        ll_audcodec_pll_assert_reset(regs);
        settle();
        ll_audcodec_pll_release_reset(regs);
        settle();
        /* CSD_EN and CSD_RST rise in one write. */
        ll_audcodec_pll_set_cfg1(regs, LOOP_FILTER | AUDCODEC_PLL_CFG1_CSD_EN |
                                           AUDCODEC_PLL_CFG1_CSD_RST);
        settle();
        ll_audcodec_pll_set_csd_rst(regs, 0);
        settle();
        if (ll_audcodec_pll_is_locked(regs)) {
            ll_audcodec_pll_set_csd_en(regs, 0);
            return SF_OK;
        }
    }
    return SF_ERR_TIMEOUT;
}

/* Gains count half decibels above the lowest step: a rough field of 6 dB and a
 * fine field whose codes above 11 are silent. */
static void apply_dac(const struct sf_audcodec *codec, AUDCODEC_TypeDef *regs)
{
    const uint32_t steps = (uint32_t)(codec->dac_gain + 3600) / 50;
    const uint32_t hold = codec->muted ? AUDCODEC_DAC_CH0_DEBUG_BYPASS : 0;

    ll_audcodec_dac_set_channel_mute(regs, 0, codec->muted);
    /* A muted output holds the idle code instead of the samples. */
    ll_audcodec_dac_set_channel_debug(regs, 0, hold | 0xFFu << AUDCODEC_DAC_CH0_DEBUG_DATA_OUT_Pos);
    ll_audcodec_dac_set_channel_volume(regs, 0, steps / 12, codec->muted ? 0xF : steps % 12);
}

static void apply_adc(const struct sf_audcodec *codec, AUDCODEC_TypeDef *regs)
{
    const uint32_t steps = (uint32_t)(codec->adc_gain + 6000) / 50;

    ll_audcodec_adc_set_channel_volume(regs, 0, steps / 12, steps % 12);
}

static void start_adc(const struct sf_audcodec *codec, AUDCODEC_TypeDef *regs, const rate_t *rate,
                      uint32_t pll)
{
    ll_audcodec_adc_set_path_config(regs,
                                    rate->adc_osr | pll << AUDCODEC_ADC_CFG_CLK_SRC_SEL_Pos |
                                        (uint32_t)rate->adc_div << AUDCODEC_ADC_CFG_CLK_DIV_Pos);
    /* Enabled, high-pass coefficient 7, 16-bit samples. */
    ll_audcodec_adc_set_channel_config(regs, 0, 0x0001001D);
    apply_adc(codec, regs);
#ifdef AUDCODEC_ADC_ANA_CFG_PSW_EN
    ll_audcodec_adc_set_psw_enable(regs, 1);
#endif
    ll_audcodec_bg_set_smpl(regs, 0);
    ll_audcodec_adc_set_micbias_enable(regs, 1);
#ifdef AUDCODEC_ADC_ANA_CFG_MICBIAS_CHOP_EN
    ll_audcodec_adc_set_micbias_chop_enable(regs, 0);
#endif
    sf_sleep_ms(3);
    /* All three converter clocks on at a fifth of the source, the chopper of the
     * bias at its slowest. */
    ll_audcodec_pll_set_cfg6(regs, 0x00DEB5C0 |
                                       (rate->adc_divided ? AUDCODEC_PLL_CFG6_SEL_CLK_ADC1 |
                                                                AUDCODEC_PLL_CFG6_SEL_CLK_ADC2
                                                          : 0) |
                                       pll << AUDCODEC_PLL_CFG6_SEL_CLK_ADC_SOURCE_Pos);
    ll_audcodec_pll_assert_reset(regs);
    settle();
    ll_audcodec_pll_release_reset(regs);
    ll_audcodec_adc1_set_diff_enable(regs, 0);
#ifdef AUDCODEC_ADC1_CFG1_DACN_EN
    ll_audcodec_adc1_set_dacn_enable(regs, 0);
#endif
    ll_audcodec_adc1_set_fsp(regs, rate->adc_fsp);
    ll_audcodec_adc1_set_vcmst(regs, 1);
    ll_audcodec_adc1_set_clear(regs, 1);
    ll_audcodec_adc1_set_gc(regs, 4); /* Gain code of the microphone amplifier. */
    ll_audcodec_adc1_set_enable(regs, 1);
    ll_audcodec_adc1_set_rstb(regs, 1); /* In reset. */
#ifdef AUDCODEC_ADC1_CFG1_VREF_SEL
    ll_audcodec_adc1_set_vref_sel(regs, 2);
#endif
    sf_sleep_ms(21);
    ll_audcodec_adc1_set_rstb(regs, 0);
    ll_audcodec_adc1_set_vcmst(regs, 0);
    ll_audcodec_adc1_set_clear(regs, 0);
    ll_audcodec_enable_adc(regs);
}

static void start_dac(const struct sf_audcodec *codec, AUDCODEC_TypeDef *regs, const rate_t *rate,
                      uint32_t pll)
{
    ll_audcodec_set_adc_en_dly_sel(regs, 3);
    ll_audcodec_dac_set_path_config(regs, rate->dac_osr | pll << AUDCODEC_DAC_CFG_CLK_SRC_SEL_Pos |
                                              1u << AUDCODEC_DAC_CFG_CLK_DIV_Pos);
    /* Enabled, DEM mode 2, 16-bit samples, sinc gain 0x14D. */
    ll_audcodec_dac_set_channel_config(regs, 0, 0x029B0009);
    /* Ramp to a new volume at zero crossings. */
    ll_audcodec_dac_set_channel_config_ext(regs, 0, 0x17);
    apply_dac(codec, regs);
    ll_audcodec_enable_dac(regs);
    ll_audcodec_pll_set_dac_clk_config(regs, 1, 1, pll, rate->dac_divided, 1);
    ll_audcodec_pll_set_chop_clocks(regs, 1, 1);
    ll_audcodec_pll_assert_reset(regs);
    settle();
    ll_audcodec_pll_release_reset(regs);
    /* Common mode first, then the amplifier, its offset and the converter. */
    ll_audcodec_dac1_set_lp_mode(regs, 0);
    ll_audcodec_dac1_set_en_os_dac(regs, 0);
    ll_audcodec_dac1_set_en_vcm(regs, 1);
    settle();
    ll_audcodec_dac1_set_en_amp(regs, 1);
    settle();
    ll_audcodec_dac1_set_en_os_dac(regs, 1);
    settle();
    ll_audcodec_dac1_set_en_dac(regs, 1);
    settle();
    ll_audcodec_dac1_set_sr(regs, 0);
}

static void power_down(struct sf_audcodec *codec, AUDCODEC_TypeDef *regs)
{
    if (codec->config.dac) {
        codec->muted = true;
        apply_dac(codec, regs);
        ll_audcodec_dac1_set_sr(regs, 1);
        settle();
        ll_audcodec_dac1_set_en_dac(regs, 0);
        settle();
        ll_audcodec_dac1_set_en_vcm(regs, 0);
        settle();
        ll_audcodec_dac1_set_en_amp(regs, 0);
        ll_audcodec_dac1_set_en_os_dac(regs, 0);
    }
    if (codec->config.adc) {
        ll_audcodec_adc1_set_enable(regs, 0);
        ll_audcodec_adc_set_micbias_enable(regs, 0);
#ifdef AUDCODEC_ADC_ANA_CFG_PSW_EN
        ll_audcodec_adc_set_psw_enable(regs, 0);
#endif
    }
    ll_audcodec_pll_set_analog_enable(regs, 0);
    ll_audcodec_pll_set_en_dig(regs, 0);
    ll_audcodec_pll_set_en_sdm(regs, 0);
    ll_audcodec_pll_set_en_clk_dig(regs, 0);
    ll_audcodec_refgen_set_enable(regs, 0);
    ll_audcodec_bg_set_enable(regs, 0);
    /* Every analog part is off. The reset returns the digital paths to their start. */
    sf_audio_reset(&codec->port);
    ll_pmuc_hxt48_disable_audio_buf(hwp_pmuc);
}

sf_err_t sf_audcodec_open(const sf_audcodec_controller_t *controller,
                          const sf_audcodec_config_t *config, sf_audcodec_handle_t *out)
{
    if (!controller || !config || !out || (!config->dac && !config->adc)) {
        return SF_ERR_INVALID_ARG;
    }
    const rate_t *rate = NULL;
    for (unsigned i = 0; i < sizeof(rates) / sizeof(rates[0]); ++i) {
        if (rates[i].rate_hz == config->sample_rate_hz) {
            rate = &rates[i];
        }
    }
    if (!rate) {
        return SF_ERR_NOT_SUPPORTED;
    }
    sf_audcodec_handle_t codec = controller->codec;
    sf_err_t err = sf_audio_claim(&codec->port, 1, SF_GATE_AUDCODEC);
    if (err != SF_OK) {
        return err;
    }
    AUDCODEC_TypeDef *regs = hwp_audcodec;
    codec->config = *config;
    codec->dac_gain = codec->adc_gain = 0;
    codec->muted = true;
    sf_audio_reset(&codec->port);
    /* The codec takes the crystal through its own buffer. */
    ll_pmuc_hxt48_enable_audio_buf(hwp_pmuc);
    references_on(regs);
    uint32_t pll = sf_audcodec_uses_pll(config->sample_rate_hz);
    if (pll) {
        err = tune_vco(regs);
        if (err == SF_OK) {
            err = lock_pll(regs);
        }
        if (err != SF_OK) {
            power_down(codec, regs);
            sf_audio_release(&codec->port);
            return err;
        }
    }
    /* The output starts muted and first. It selects the start delay of the
     * microphone converter, whose start resets the PLL dividers once more. */
    if (config->dac) {
        start_dac(codec, regs, rate, pll);
    }
    if (config->adc) {
        start_adc(codec, regs, rate, pll);
    }
    *out = codec;
    return SF_OK;
}

sf_err_t sf_audcodec_set_dac_gain(sf_audcodec_handle_t codec, int16_t gain)
{
    if (!codec || gain < -3600 || gain > 0) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_audio_lock(&codec->port);
    if (err != SF_OK) {
        return err;
    }
    if (codec->config.dac) {
        codec->dac_gain = gain;
        apply_dac(codec, hwp_audcodec);
    } else {
        err = SF_ERR_INVALID_STATE;
    }
    sf_audio_unlock(&codec->port);
    return err;
}

sf_err_t sf_audcodec_set_adc_gain(sf_audcodec_handle_t codec, int16_t gain)
{
    if (!codec || gain < -6000 || gain > 3000) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_audio_lock(&codec->port);
    if (err != SF_OK) {
        return err;
    }
    if (codec->config.adc) {
        codec->adc_gain = gain;
        apply_adc(codec, hwp_audcodec);
    } else {
        err = SF_ERR_INVALID_STATE;
    }
    sf_audio_unlock(&codec->port);
    return err;
}

sf_err_t sf_audcodec_mute_dac(sf_audcodec_handle_t codec, bool mute)
{
    if (!codec) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_audio_lock(&codec->port);
    if (err != SF_OK) {
        return err;
    }
    if (codec->config.dac) {
        codec->muted = mute;
        apply_dac(codec, hwp_audcodec);
    } else {
        err = SF_ERR_INVALID_STATE;
    }
    sf_audio_unlock(&codec->port);
    return err;
}

sf_err_t sf_audcodec_close(sf_audcodec_handle_t codec)
{
    if (!codec) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_audio_lock(&codec->port);
    if (err == SF_OK) {
        power_down(codec, hwp_audcodec);
        sf_audio_unlock(&codec->port);
        sf_audio_release(&codec->port);
    }
    return err;
}
