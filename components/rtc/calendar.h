#ifndef SF_RTC_CALENDAR_H
#define SF_RTC_CALENDAR_H

#include "components/rtc/rtc.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool sf_rtc_time_valid(uint8_t hour, uint8_t minute, uint8_t second);
/* Monday = 1, Sunday = 7. Invalid calendar values return zero. */
uint8_t sf_rtc_weekday(const sf_rtc_datetime_t *value);
uint32_t sf_rtc_bcd(uint8_t value);
uint8_t sf_rtc_decimal(uint32_t bcd);

#ifdef __cplusplus
}
#endif

#endif
