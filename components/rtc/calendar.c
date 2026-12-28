#include "components/rtc/calendar.h"

bool sf_rtc_time_valid(uint8_t hour, uint8_t minute, uint8_t second)
{
    return hour < 24 && minute < 60 && second < 60;
}

uint8_t sf_rtc_weekday(const sf_rtc_datetime_t *value)
{
    if (!value || value->year < 2000 || value->year > 2099 || !value->month || value->month > 12 ||
        !value->day || !sf_rtc_time_valid(value->hour, value->minute, value->second)) {
        return 0;
    }
    static const uint16_t starts[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365};
    unsigned month = value->month;
    unsigned year = value->year - 2000;
    bool leap = year % 4 == 0; /* The only century in range, 2000, is a leap year. */
    unsigned length = starts[month] - starts[month - 1] + (leap && month == 2);
    if (value->day > length) {
        return 0;
    }
    /* 2000-01-01 is Saturday. Count completed leap days from that epoch. */
    unsigned days = 365 * year + (year + 3) / 4 + starts[month - 1] + (leap && month > 2);
    return (days + value->day - 1 + 5) % 7 + 1;
}

uint32_t sf_rtc_bcd(uint8_t value)
{
    return ((value / 10u) << 4) | (value % 10u);
}

uint8_t sf_rtc_decimal(uint32_t bcd)
{
    return bcd > 0x99 || (bcd & 15) > 9 ? UINT8_MAX : (bcd >> 4) * 10 + (bcd & 15);
}
