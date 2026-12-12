#pragma once
//
// Keeping the sign running without anyone having to walk over and replug it,
// the way the MegaTree props do (MegaTree show/src/ShowTime.cpp):
//
// - Core 1 (Bluetooth) beats a heartbeat. If it stops for kCore1StuckUs, core
//   0 reboots the board, because nothing on core 1 can fix a hung core 1. The
//   reboots are counted in a watchdog scratch register, so a board that hangs
//   every time gives up after kMaxStuckReboots in a row and just keeps the
//   lights going. Ten healthy minutes clear the count.
// - Core 0 feeds the hardware watchdog every frame, so a hung core 0 reboots
//   too.
// - The mode and brightness are kept in another scratch register, so a reboot
//   (either kind, or `r`) comes back showing what it was showing, instead of
//   going dark in the middle of the day. A power cycle still starts dark.

#include <stdint.h>

namespace sign {

class Health {
   public:
    /// @brief Core 0, first thing: reads what the last boot left in the
    /// scratch registers.
    static void init();

    /// @brief Core 0, once the lights are set up: starts the hardware
    /// watchdog.
    static void startWatchdog();

    /// @brief Core 1: says it's alive, and what it's doing.
    static void beat(const char* where);

    /// @brief Core 1: says what it's doing without counting as alive (so a
    /// core 1 that's up but useless, e.g. Bluetooth never started, still gets
    /// rebooted).
    static void at(const char* where);

    /// @brief Core 0, every frame: feeds the watchdog and reboots if core 1
    /// is stuck.
    static void watch();

    /// @brief Core 0: core 1 is stuck (or never got going). Reboots, unless
    /// that's already happened kMaxStuckReboots times in a row, in which case
    /// it logs once and returns so the lights carry on.
    static void core1Stuck(const char* why);

    /// @brief Reboots now, keeping the saved mode and brightness.
    [[noreturn]] static void reboot(const char* why);

    /// @brief Remembers the mode and brightness across a reboot.
    static void saveState(uint8_t mode, uint8_t brightness);

    /// @brief What saveState kept before the last reboot, if anything.
    static bool savedState(uint8_t& mode, uint8_t& brightness);

    static const char* core1Where();
    static uint64_t usSinceCore1Beat();
    static uint32_t stuckReboots();
    /// @brief Why this boot happened: "power on", "watchdog" or "reboot".
    static const char* bootReason();
};

}  // namespace sign
