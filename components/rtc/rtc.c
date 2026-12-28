#include "components/rtc/rtc.h"
#include "components/rtc/calendar.h"
#include "components/driver/port.h"
#include "ll_rtc.h"
#include <stddef.h>

struct sf_rtc_controller {
    RTC_TypeDef *regs;
};

struct sf_rtc_instance {
    sf_driver_port_t port;
    uint32_t clock_hz;
    sf_rtc_alarm_t alarm;
};

const sf_rtc_controller_t sf_rtc = {hwp_rtc};
static struct sf_rtc_instance calendar;
enum { POLLS = 65536, READ_ATTEMPTS = 4 };

sf_err_t sf_rtc_open(const sf_rtc_controller_t *controller, const sf_rtc_config_t *config,
                     sf_rtc_handle_t *out)
{
    uint32_t hz = config ? config->clock_hz : 0;
    if (controller != &sf_rtc || !out || (hz && (hz < 256 || hz > UINT16_MAX))) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err = sf_driver_port_claim(&calendar.port, 1);
    if (err == SF_OK) {
        calendar.clock_hz = hz;
        *out = &calendar;
    }
    return err;
}

static sf_err_t lock(sf_rtc_handle_t rtc)
{
    if (rtc != &calendar) {
        return SF_ERR_INVALID_ARG;
    }
    return __get_IPSR() ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&rtc->port, 0);
}

static bool wait_flag(uint32_t flag)
{
    for (uint32_t i = 0; i < POLLS; ++i) {
        if (READ_BIT(sf_rtc.regs->ISR, flag)) {
            return true;
        }
    }
    return false;
}

static sf_err_t ready(void)
{
    uint32_t status = sf_rtc.regs->ISR;
    if (status & RTC_ISR_INIT) {
        return SF_ERR_BUSY;
    }
    if (READ_BIT(sf_rtc.regs->CR, RTC_CR_FMT | RTC_CR_BYPSHAD)) {
        return SF_ERR_NOT_SUPPORTED;
    }
    if (!(status & RTC_ISR_INITS)) {
        return SF_ERR_INVALID_STATE;
    }
    return wait_flag(RTC_ISR_RSF) ? SF_OK : SF_ERR_TIMEOUT;
}

static sf_err_t decode(uint32_t tr, uint32_t dr, sf_rtc_datetime_t *out)
{
    if ((dr & RTC_DR_CB) || (tr & RTC_TR_PM)) {
        return SF_ERR_NOT_SUPPORTED;
    }
    sf_rtc_datetime_t value = {
        .year = 2000 + sf_rtc_decimal((dr & (RTC_DR_YT | RTC_DR_YU)) >> RTC_DR_YU_Pos),
        .month = sf_rtc_decimal((dr & (RTC_DR_MT | RTC_DR_MU)) >> RTC_DR_MU_Pos),
        .day = sf_rtc_decimal((dr & (RTC_DR_DT | RTC_DR_DU)) >> RTC_DR_DU_Pos),
        .hour = sf_rtc_decimal((tr & (RTC_TR_HT | RTC_TR_HU)) >> RTC_TR_HU_Pos),
        .minute = sf_rtc_decimal((tr & (RTC_TR_MNT | RTC_TR_MNU)) >> RTC_TR_MNU_Pos),
        .second = sf_rtc_decimal((tr & (RTC_TR_ST | RTC_TR_SU)) >> RTC_TR_SU_Pos),
    };
    if (!sf_rtc_weekday(&value)) {
        return SF_ERR_IO;
    }
    *out = value;
    return SF_OK;
}

static sf_err_t snapshot(sf_rtc_datetime_t *out)
{
#ifdef HPSYS_CFG_RTC_DR_RSF
    /* SF32LB57 adds a second synchronization flag on the HCPU mirror. */
    uint32_t polls = POLLS;
    while (!(ll_rtc_get_date_shadow(hwp_hpsys_cfg) & HPSYS_CFG_RTC_DR_RSF)) {
        if (!--polls) {
            return SF_ERR_TIMEOUT;
        }
    }
#endif
    for (unsigned i = 0; i < READ_ATTEMPTS; ++i) {
        /* Read TR followed by DR to unlock the shadow even across midnight.
         * A reported collision requires a new pair, never a lone DR retry. */
        uint32_t mask = __get_PRIMASK();
        __disable_irq();
        uint32_t tr = ll_rtc_get_time_shadow(hwp_hpsys_cfg);
        uint32_t dr = ll_rtc_get_date_shadow(hwp_hpsys_cfg);
        __set_PRIMASK(mask);
#ifdef HPSYS_CFG_RTC_DR_RSF
        if (!(dr & HPSYS_CFG_RTC_DR_RSF)) {
            continue;
        }
#endif
        if (!(dr & RTC_DR_ERR)) {
            return decode(tr, dr, out);
        }
    }
    return SF_ERR_IO;
}

sf_err_t sf_rtc_read(sf_rtc_handle_t rtc, sf_rtc_datetime_t *out)
{
    if (!out) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(rtc);
    if (err == SF_OK) {
        err = ready();
        if (err == SF_OK) {
            err = snapshot(out);
        }
        sf_driver_port_unlock(&rtc->port);
    }
    return err;
}

static sf_err_t set_calendar(sf_rtc_handle_t rtc, const sf_rtc_datetime_t *value, uint8_t weekday)
{
    RTC_TypeDef *regs = sf_rtc.regs;
    if (rtc->alarm.on_alarm ||
        (regs->CR &
         (RTC_CR_ALRME | RTC_CR_ALRMIE | RTC_CR_WUTE | RTC_CR_WUTIE | RTC_CR_TSE | RTC_CR_TSIE)) ||
        (regs->ISR & (RTC_ISR_INIT | RTC_ISR_SHPF))) {
        return SF_ERR_BUSY;
    }
    if (ll_rtc_is_bypass_shadow(regs)) {
        return SF_ERR_NOT_SUPPORTED;
    }
    /* The LL blocking init/sync helpers have no failure path on a stopped clock. */
    SET_BIT(regs->ISR, RTC_ISR_INIT);
    if (!wait_flag(RTC_ISR_INITF)) {
        ll_rtc_exit_init_mode(regs);
        return SF_ERR_TIMEOUT;
    }
    ll_rtc_set_time_format_24h(regs);
    if (rtc->clock_hz) {
        /* DIVB = 256 gives an exact 14-bit fractional DIVA for integer Hz. */
        ll_rtc_set_prescaler(regs, rtc->clock_hz >> 8, 256);
        ll_rtc_set_prescaler_frac(regs, (rtc->clock_hz & 255) << 6);
    }
    ll_rtc_set_time(regs, value->hour, value->minute, value->second);
    /* One date write also clears the century bit for the entire supported range. */
    WRITE_REG(regs->DR, (sf_rtc_bcd(value->year - 2000) << RTC_DR_YU_Pos) |
                            ((uint32_t)weekday << RTC_DR_WD_Pos) |
                            (sf_rtc_bcd(value->month) << RTC_DR_MU_Pos) |
                            (sf_rtc_bcd(value->day) << RTC_DR_DU_Pos));
    ll_rtc_exit_init_mode(regs);
    CLEAR_BIT(regs->ISR, RTC_ISR_RSF);
    if (!wait_flag(RTC_ISR_RSF)) {
        return SF_ERR_TIMEOUT;
    }
#ifdef HPSYS_CFG_RTC_DR_RSF
    CLEAR_BIT(hwp_hpsys_cfg->RTC_DR, HPSYS_CFG_RTC_DR_RSF);
#endif
    return SF_OK;
}

sf_err_t sf_rtc_set(sf_rtc_handle_t rtc, const sf_rtc_datetime_t *value)
{
    uint8_t weekday = sf_rtc_weekday(value);
    if (!weekday) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(rtc);
    if (err == SF_OK) {
        err = set_calendar(rtc, value, weekday);
        sf_driver_port_unlock(&rtc->port);
    }
    return err;
}

static sf_err_t arm(sf_rtc_handle_t rtc, const sf_rtc_alarm_t *alarm)
{
    RTC_TypeDef *regs = sf_rtc.regs;
    if (rtc->alarm.on_alarm ||
        (regs->CR & (RTC_CR_ALRME | RTC_CR_ALRMIE | RTC_CR_TSIE | RTC_CR_WUTIE)) ||
        ll_rtc_get_alarm_flag(regs) || NVIC_GetEnableIRQ(RTC_IRQn)) {
        return SF_ERR_BUSY;
    }
    sf_err_t err = ready();
    if (err != SF_OK) {
        return err;
    }
    if (!wait_flag(RTC_ISR_ALRMWF)) {
        return SF_ERR_TIMEOUT;
    }
    WRITE_REG(regs->ALRMTR, (sf_rtc_bcd(alarm->hour) << RTC_ALRMTR_HU_Pos) |
                                (sf_rtc_bcd(alarm->minute) << RTC_ALRMTR_MNU_Pos) |
                                (sf_rtc_bcd(alarm->second) << RTC_ALRMTR_SU_Pos));
    /* MSKSS = 0 ignores the subsecond field. Mask all date comparisons. */
    WRITE_REG(regs->ALRMDR, RTC_ALRMDR_MSKWD | RTC_ALRMDR_MSKM | RTC_ALRMDR_MSKD);
    rtc->alarm = *alarm;
    NVIC_ClearPendingIRQ(RTC_IRQn);
    NVIC_SetPriority(RTC_IRQn, 5);
    ll_rtc_enable_alarm_interrupt(regs);
    ll_rtc_enable_alarm(regs);
    NVIC_EnableIRQ(RTC_IRQn);
    return SF_OK;
}

sf_err_t sf_rtc_set_alarm(sf_rtc_handle_t rtc, const sf_rtc_alarm_t *alarm)
{
    if (!alarm || !alarm->on_alarm ||
        !sf_rtc_time_valid(alarm->hour, alarm->minute, alarm->second)) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(rtc);
    if (err == SF_OK) {
        err = arm(rtc, alarm);
        sf_driver_port_unlock(&rtc->port);
    }
    return err;
}

static void acknowledge_alarm(void)
{
    /* A wakeup or timestamp can arrive between the ISR read and write.
     * Write one to every other W0C bit and preserve the INIT request. */
    RTC_TypeDef *regs = sf_rtc.regs;
    uint32_t keep = RTC_ISR_WUTF | RTC_ISR_TSF | RTC_ISR_TSOVF | RTC_ISR_RSF;
    WRITE_REG(regs->ISR, (READ_REG(regs->ISR) & RTC_ISR_INIT) | keep);
}

static sf_err_t cancel(sf_rtc_handle_t rtc)
{
    if (rtc->alarm.on_alarm) {
        NVIC_DisableIRQ(RTC_IRQn);
        ll_rtc_disable_alarm_interrupt(sf_rtc.regs);
        ll_rtc_disable_alarm(sf_rtc.regs);
        if (!wait_flag(RTC_ISR_ALRMWF)) {
            return SF_ERR_TIMEOUT;
        }
        acknowledge_alarm();
        NVIC_ClearPendingIRQ(RTC_IRQn);
        rtc->alarm = (sf_rtc_alarm_t){0};
    }
    return SF_OK;
}

sf_err_t sf_rtc_cancel_alarm(sf_rtc_handle_t rtc)
{
    sf_err_t err = lock(rtc);
    if (err == SF_OK) {
        err = cancel(rtc);
        sf_driver_port_unlock(&rtc->port);
    }
    return err;
}

sf_err_t sf_rtc_close(sf_rtc_handle_t rtc)
{
    sf_err_t err = sf_rtc_cancel_alarm(rtc);
    if (err == SF_OK) {
        sf_driver_port_release(&rtc->port);
    }
    return err;
}

void RTC_IRQHandler(void)
{
    if (calendar.alarm.on_alarm && (sf_rtc.regs->CR & RTC_CR_ALRMIE) &&
        ll_rtc_get_alarm_flag(sf_rtc.regs)) {
        acknowledge_alarm();
        calendar.alarm.on_alarm(&calendar, calendar.alarm.user);
    }
}
