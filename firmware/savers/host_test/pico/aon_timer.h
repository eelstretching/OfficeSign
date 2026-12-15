#pragma once
#include <time.h>
#include <stdint.h>
extern uint64_t gFakeUs;
// The fake clock starts at 19:14:50 and follows gFakeUs.
static inline bool aon_timer_get_time_calendar(struct tm* tm) {
    time_t s = 19 * 3600 + 14 * 60 + 50 + (time_t)(gFakeUs / 1000000);
    gmtime_r(&s, tm);
    return true;
}
