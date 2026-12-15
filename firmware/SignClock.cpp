#include "SignClock.h"

#include <stdio.h>
#include <time.h>

#include "SignLog.h"
#include "pico/aon_timer.h"
#include "pico/stdlib.h"

#ifdef LED_PROCESSOR_BOARD
#include "hardware/i2c.h"
#endif

namespace sign {

static bool timeSet = false;

/// @brief Days since 1970-01-01 for a civil date (Howard Hinnant's
/// days_from_civil), so we needn't rely on timegm().
static int64_t daysFromCivil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

// The sign's time zone. The sign shows local time (and the laptop sends local
// time); the DS3231 keeps UTC, like every other board in the project (rtc_set,
// the MegaTree props). Fixed at US Eastern with US daylight saving; change
// these for somewhere else.
#ifndef SIGN_UTC_OFFSET_MINUTES
#define SIGN_UTC_OFFSET_MINUTES (-300)
#endif
#ifndef SIGN_US_DST
#define SIGN_US_DST 1
#endif

/// @brief The day of the month of the nth Sunday (n from 1) of a month.
static int nthSunday(int year, unsigned month, int nth) {
    int dow = (int)((daysFromCivil(year, month, 1) + 4) % 7);  // 0 = Sunday
    return 1 + (7 - dow) % 7 + 7 * (nth - 1);
}

/// @brief Whether US daylight saving is on at this UTC time: from 2 am
/// standard time on the second Sunday in March to 2 am daylight time on the
/// first Sunday in November.
static bool isDst(int64_t utc) {
#if SIGN_US_DST
    time_t t = (time_t)utc;
    struct tm tm = {};
    gmtime_r(&t, &tm);
    int year = tm.tm_year + 1900;
    int64_t std = (int64_t)SIGN_UTC_OFFSET_MINUTES * 60;
    int64_t start = daysFromCivil(year, 3, (unsigned)nthSunday(year, 3, 2)) * 86400 +
                    2 * 3600 - std;
    int64_t end = daysFromCivil(year, 11, (unsigned)nthSunday(year, 11, 1)) * 86400 +
                  2 * 3600 - (std + 3600);
    return utc >= start && utc < end;
#else
    (void)utc;
    return false;
#endif
}

/// @brief Local time (seconds since 1970, as if UTC) for a UTC time.
int64_t SignClock::utcToLocal(int64_t utc) {
    return utc + (int64_t)SIGN_UTC_OFFSET_MINUTES * 60 + (isDst(utc) ? 3600 : 0);
}

/// @brief UTC for a local time. (In the hour that repeats when daylight
/// saving ends, it picks the second one; nobody will notice.)
[[maybe_unused]] static int64_t localToUtc(int64_t local) {
    int64_t u = local - (int64_t)SIGN_UTC_OFFSET_MINUTES * 60;
    return isDst(u - 3600) ? u - 3600 : u;
}

static char statusText[96] = "not started";

static void setAon(int64_t localEpochSeconds) {
    struct timespec ts;
    ts.tv_sec = (time_t)localEpochSeconds;
    ts.tv_nsec = 0;
    if (aon_timer_is_running()) {
        aon_timer_set_time(&ts);
    } else {
        aon_timer_start(&ts);
    }
}

#ifdef LED_PROCESSOR_BOARD

#define RTC_I2C I2C_INSTANCE(LED_PROCESSOR_BOARD_RTC_I2C)
static constexpr uint SDA = LED_PROCESSOR_BOARD_RTC_SDA_PIN;
static constexpr uint SCL = LED_PROCESSOR_BOARD_RTC_SCL_PIN;
static constexpr uint8_t kAddr = 0x68;
static constexpr uint kTimeoutUs = 20000;
static constexpr uint8_t kStatusReg = 0x0f;
static constexpr uint8_t kOscStopped = 0x80;  // OSF: it lost power.

static bool rtcOk = false;


static uint8_t bcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }
static uint8_t unbcd(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0f)); }

/// @brief Frees an I2C bus the DS3231 is holding: up to nine clocks on SCL
/// let it finish a byte a reset interrupted, and a stop ends the transfer.
/// Same as the MegaTree's rtcBusRecover().
static bool busRecover() {
    gpio_init(SDA);
    gpio_init(SCL);
    gpio_pull_up(SDA);
    gpio_pull_up(SCL);
    // Open drain by hand: output low to pull down, input to let it float up.
    gpio_put(SDA, 0);
    gpio_put(SCL, 0);
    gpio_set_dir(SDA, GPIO_IN);
    gpio_set_dir(SCL, GPIO_IN);
    sleep_us(10);
    if (!gpio_get(SCL)) {
        signLog("Clock: the DS3231's I2C clock line (GPIO%u) is stuck low", SCL);
        return false;
    }
    if (gpio_get(SDA)) {
        return true;
    }
    int clocks = 0;
    while (!gpio_get(SDA) && clocks < 9) {
        gpio_set_dir(SCL, GPIO_OUT);
        sleep_us(5);
        gpio_set_dir(SCL, GPIO_IN);
        sleep_us(5);
        clocks++;
    }
    gpio_set_dir(SDA, GPIO_OUT);
    sleep_us(5);
    gpio_set_dir(SCL, GPIO_IN);
    sleep_us(5);
    gpio_set_dir(SDA, GPIO_IN);
    sleep_us(5);
    bool freed = gpio_get(SDA) && gpio_get(SCL);
    signLog("Clock: the DS3231 was holding the I2C bus; %d clocks %s it", clocks,
            freed ? "freed" : "did NOT free");
    return freed;
}

static bool readRegs(uint8_t reg, uint8_t* buf, size_t n) {
    return i2c_write_timeout_us(RTC_I2C, kAddr, &reg, 1, true, kTimeoutUs) == 1 &&
           i2c_read_timeout_us(RTC_I2C, kAddr, buf, n, false, kTimeoutUs) == (int)n;
}

static bool writeRegs(const uint8_t* buf, size_t n) {
    return i2c_write_timeout_us(RTC_I2C, kAddr, buf, n, false, kTimeoutUs) == (int)n;
}

/// @brief Reads the DS3231's time (UTC), as seconds since 1970.
static bool rtcRead(int64_t& seconds) {
    uint8_t r[7];
    if (!readRegs(0x00, r, sizeof r)) {
        return false;
    }
    int sec = unbcd(r[0] & 0x7f);
    int min = unbcd(r[1] & 0x7f);
    int hour;
    if (r[2] & 0x40) {  // 12 hour mode (we never set it, but someone might)
        hour = unbcd(r[2] & 0x1f) % 12 + ((r[2] & 0x20) ? 12 : 0);
    } else {
        hour = unbcd(r[2] & 0x3f);
    }
    int day = unbcd(r[4] & 0x3f);
    int month = unbcd(r[5] & 0x1f);
    int year = 2000 + unbcd(r[6]) + ((r[5] & 0x80) ? 100 : 0);
    if (sec > 59 || min > 59 || hour > 23 || day < 1 || day > 31 || month < 1 || month > 12) {
        signLog("Clock: the DS3231 says nonsense (%02x %02x %02x %02x %02x %02x)", r[0],
                r[1], r[2], r[4], r[5], r[6]);
        return false;
    }
    seconds = daysFromCivil(year, (unsigned)month, (unsigned)day) * 86400 + hour * 3600 +
              min * 60 + sec;
    return true;
}

static bool rtcWrite(int64_t seconds) {
    time_t t = (time_t)seconds;
    struct tm tm = {};
    gmtime_r(&t, &tm);
    int year = tm.tm_year + 1900;
    if (year < 2000 || year > 2199) {
        return false;
    }
    uint8_t century = year >= 2100 ? 0x80 : 0;
    uint8_t b[8] = {0x00,
                    bcd((uint8_t)tm.tm_sec),
                    bcd((uint8_t)tm.tm_min),
                    bcd((uint8_t)tm.tm_hour),  // 24 hour mode
                    (uint8_t)(tm.tm_wday + 1),
                    bcd((uint8_t)tm.tm_mday),
                    (uint8_t)(bcd((uint8_t)(tm.tm_mon + 1)) | century),
                    bcd((uint8_t)(year % 100))};
    if (!writeRegs(b, sizeof b)) {
        return false;
    }
    // Clear "oscillator stopped": the time is good again.
    uint8_t st;
    if (!readRegs(kStatusReg, &st, 1)) {
        return false;
    }
    uint8_t w[2] = {kStatusReg, (uint8_t)(st & ~kOscStopped)};
    return writeRegs(w, sizeof w);
}

void SignClock::start() {
    int64_t seconds = 0;
    if (!busRecover()) {
        snprintf(statusText, sizeof statusText, "no DS3231 (I2C bus stuck)");
    } else {
        i2c_init(RTC_I2C, 100 * 1000);
        gpio_set_function(SDA, GPIO_FUNC_I2C);
        gpio_set_function(SCL, GPIO_FUNC_I2C);
        gpio_pull_up(SDA);
        gpio_pull_up(SCL);
        uint8_t st = 0;
        if (!readRegs(kStatusReg, &st, 1)) {
            snprintf(statusText, sizeof statusText, "no answer from the DS3231");
        } else {
            rtcOk = true;
            if (st & kOscStopped) {
                snprintf(statusText, sizeof statusText,
                         "DS3231 lost power (battery?); waiting for the laptop or t");
            } else if (!rtcRead(seconds)) {
                snprintf(statusText, sizeof statusText, "DS3231 read failed");
            } else {
                setAon(SignClock::utcToLocal(seconds));
                timeSet = true;
                snprintf(statusText, sizeof statusText, "from the DS3231 (UTC) at boot, shown as %s",
                         isDst(seconds) ? "EDT" : "EST");
            }
        }
    }
    signLog("Clock: %s", statusText);
    if (!timeSet) {
        setAon(0);
    }
}

void SignClock::set(int64_t localEpochSeconds, const char* from) {
    setAon(localEpochSeconds);
    timeSet = true;
    if (!rtcOk) {
        snprintf(statusText, sizeof statusText, "set by %s (no DS3231 to keep it)", from);
    } else if (rtcWrite(localToUtc(localEpochSeconds))) {
        snprintf(statusText, sizeof statusText, "set by %s, saved in the DS3231 as UTC", from);
    } else {
        snprintf(statusText, sizeof statusText, "set by %s; DS3231 write FAILED", from);
        signLog("Clock: couldn't write the DS3231");
    }
}

#else  // No DS3231 on a plain Pico 2 W.

void SignClock::start() {
    setAon(0);
    snprintf(statusText, sizeof statusText, "not set yet (no RTC on this board)");
}

void SignClock::set(int64_t localEpochSeconds, const char* from) {
    setAon(localEpochSeconds);
    timeSet = true;
    snprintf(statusText, sizeof statusText, "set by %s (no RTC on this board)", from);
}

#endif

bool SignClock::isSet() { return timeSet; }

const char* SignClock::status() { return statusText; }

}  // namespace sign
