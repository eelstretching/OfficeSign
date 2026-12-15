#pragma once
//
// The sign's clock. The always-on timer (pico/aon_timer.h) keeps the time
// while the board runs; on the LED processor board the DS3231 keeps it across
// power cuts, so the sign has the right time at boot without waiting for the
// laptop. Whenever the time is set (the laptop's SET_TIME, or `t` on the
// serial port), it's written to the DS3231 too.
//
// Like the rest of the sign, the time is local wall-clock time stored as if
// it were UTC (see SignMessage::localEpochSeconds). The DS3231 holds UTC, as
// on every other board in the project (rtc_set, the MegaTree props), so the
// sign converts with its time zone: US Eastern with daylight saving, unless
// SIGN_UTC_OFFSET_MINUTES / SIGN_US_DST say otherwise.
//
// Every DS3231 transfer has a timeout, and the I2C bus is freed first at boot
// (a reset mid-read can leave the DS3231 holding SDA low): the MegaTree's
// DS3231 hung its core twice before it got both.

#include <stdint.h>

namespace sign {

class SignClock {
   public:
    /// @brief Starts the always-on timer, from the DS3231 if there is one
    /// with a good time, else from 1970 until somebody sets it.
    static void start();

    /// @brief Sets the time (local seconds since 1970) and saves it in the
    /// DS3231.
    static void set(int64_t localEpochSeconds, const char* from);

    /// @brief Local time (seconds since 1970, as if UTC) for a UTC time, in
    /// the sign's time zone. Safe on either core.
    static int64_t utcToLocal(int64_t utc);

    /// @brief Whether the time has been set (from the DS3231, the laptop or
    /// `t`) since boot.
    static bool isSet();

    /// @brief One line on where the time came from and the DS3231's state.
    static const char* status();
};

}  // namespace sign
