#ifndef SF_RTC_H
#define SF_RTC_H

#include "components/driver/error.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_rtc_controller sf_rtc_controller_t;
extern const sf_rtc_controller_t sf_rtc;
typedef struct sf_rtc_instance *sf_rtc_handle_t;

typedef struct {
    /* Selected low-frequency source in Hz, 256..65535. Only sf_rtc_set
     * programs the prescaler. Zero keeps the inherited divider. */
    uint32_t clock_hz;
} sf_rtc_config_t;

typedef struct {
    uint16_t year;                /* 2000..2099 */
    uint8_t month, day;           /* 1-based */
    uint8_t hour, minute, second; /* 24-hour clock */
} sf_rtc_datetime_t;

typedef struct {
    uint8_t hour, minute, second;
    void (*on_alarm)(sf_rtc_handle_t rtc, void *user); /* Daily, IRQ priority 5. */
    void *user;
} sf_rtc_alarm_t;

/* Attach without resetting the calendar or selecting an oscillator. NULL
 * config preserves the divider. Serialize lifetime changes in task context. */
sf_err_t sf_rtc_open(const sf_rtc_controller_t *controller, const sf_rtc_config_t *config,
                     sf_rtc_handle_t *out);
/* Coherent calendar snapshot. Only success changes the output. */
sf_err_t sf_rtc_read(sf_rtc_handle_t rtc, sf_rtc_datetime_t *out);
/* Set date and time together. If synchronization times out, read back the
 * calendar before retrying. The driver calculates the weekday. */
sf_err_t sf_rtc_set(sf_rtc_handle_t rtc, const sf_rtc_datetime_t *value);
/* Explicitly cancel an active alarm before setting another or changing time. */
sf_err_t sf_rtc_set_alarm(sf_rtc_handle_t rtc, const sf_rtc_alarm_t *alarm);
sf_err_t sf_rtc_cancel_alarm(sf_rtc_handle_t rtc);
/* Cancel only an alarm owned by this handle. On timeout retain and retry. */
sf_err_t sf_rtc_close(sf_rtc_handle_t rtc);

#ifdef __cplusplus
}
#endif
#endif
