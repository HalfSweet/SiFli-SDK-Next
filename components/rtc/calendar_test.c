#include "components/rtc/calendar.h"
#include <assert.h>

int main(void)
{
    const unsigned lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    unsigned next = 6;
    unsigned total = 0;
    sf_rtc_datetime_t value = {.hour = 23, .minute = 59, .second = 59};
    for (value.year = 2000; value.year < 2100; ++value.year) {
        for (value.month = 1; value.month <= 12; ++value.month) {
            unsigned days = lengths[value.month - 1] + (value.month == 2 && value.year % 4 == 0);
            for (value.day = 1; value.day <= days; ++value.day) {
                assert(sf_rtc_weekday(&value) == next);
                next = next % 7 + 1;
                ++total;
            }
            assert(sf_rtc_weekday(&value) == 0);
        }
    }
    assert(total == 36525);
    value = (sf_rtc_datetime_t){2100, 1, 1, 0, 0, 0};
    assert(!sf_rtc_weekday(&value));
    value.year = 1999;
    assert(!sf_rtc_weekday(&value));
    assert(!sf_rtc_time_valid(24, 0, 0));
    assert(!sf_rtc_time_valid(1, 60, 0));
    assert(!sf_rtc_time_valid(12, 30, 60));
    for (unsigned i = 0; i <= UINT8_MAX; ++i) {
        if (i / 16 > 9 || i % 16 > 9) {
            assert(sf_rtc_decimal(i) == UINT8_MAX);
        } else {
            assert(sf_rtc_bcd(sf_rtc_decimal(i)) == i);
        }
    }
    return 0;
}
