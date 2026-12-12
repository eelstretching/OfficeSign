#include "SignHealth.h"

#include <stdio.h>

#include "SignLog.h"
#include "hardware/watchdog.h"
#include "pico/time.h"

namespace sign {

// How long core 1 can go without a beat before core 0 reboots the board.
// Nothing core 1 does legitimately takes this long between beats.
static constexpr uint64_t kCore1StuckUs = 30ull * 1000000;
// Reboots in a row for a stuck core 1 before we give up and leave it.
static constexpr uint32_t kMaxStuckReboots = 5;
// Healthy time that clears the count.
static constexpr uint64_t kHealthyUs = 10ull * 60 * 1000000;
// The hardware watchdog: core 0 draws a frame every 25 ms, and the longest
// thing that stops it is core 1 pausing it for a Bluetooth flash write (tens
// of milliseconds), so this is plenty.
static constexpr uint32_t kWatchdogMs = 5000;

// Scratch registers 0-3 are ours (the SDK uses 4-7). MegaTree uses 0 for OTA,
// so keep the same numbers here in case the sign ever gets OTA.
static constexpr int kStuckReg = 1;
static constexpr uint32_t kStuckMagic = 0x57c10000u;
static constexpr int kStateReg = 2;
static constexpr uint32_t kStateMagic = 0x5e700000u;

static volatile uint64_t core1BeatUs = 0;
static const char* volatile where = "not started";
static uint32_t stuck = 0;
static const char* reason = "power on";
static bool watchdogOn = false;

void Health::init() {
    if (watchdog_enable_caused_reboot()) {
        reason = "watchdog (core 0 stopped)";
    } else if (watchdog_caused_reboot()) {
        reason = "reboot";
    }
    uint32_t s = watchdog_hw->scratch[kStuckReg];
    if ((s & 0xffff0000u) == kStuckMagic && reason[0] != 'p') {
        stuck = s & 0xffffu;
    }
    watchdog_hw->scratch[kStuckReg] = 0;
    if (reason[0] == 'p') {
        // Power on: the scratch registers can hold anything.
        watchdog_hw->scratch[kStateReg] = 0;
    }
}

void Health::startWatchdog() {
    watchdog_enable(kWatchdogMs, true);
    watchdogOn = true;
}

void Health::beat(const char* w) {
    where = w;
    core1BeatUs = time_us_64();
}

void Health::at(const char* w) { where = w; }

void Health::watch() {
    if (watchdogOn) {
        watchdog_update();
    }
    uint64_t beat = core1BeatUs;
    uint64_t now = time_us_64();
    if (stuck > 0 && now > kHealthyUs && now - beat < kCore1StuckUs) {
        signLog("Health: healthy for 10 minutes; clearing the reboot count (%lu)",
                (unsigned long)stuck);
        stuck = 0;
    }
    if (beat == 0 || now - beat < kCore1StuckUs) {
        return;
    }
    char why[64];
    snprintf(why, sizeof why, "no beat for %llu s, last at: %s",
             (unsigned long long)((now - beat) / 1000000), where);
    core1Stuck(why);
}

void Health::core1Stuck(const char* why) {
    static bool gaveUp = false;
    if (stuck >= kMaxStuckReboots) {
        if (!gaveUp) {
            signLog("Health: core 1 is stuck again (%s) after %lu reboots in a "
                    "row; leaving it, the lights go on",
                    why, (unsigned long)stuck);
            gaveUp = true;
        }
        return;
    }
    signLog("Health: core 1 is stuck (%s); rebooting, try %lu of %lu", why,
            (unsigned long)(stuck + 1), (unsigned long)kMaxStuckReboots);
    watchdog_hw->scratch[kStuckReg] = kStuckMagic | (stuck + 1);
    reboot("core 1 stuck");
}

void Health::reboot(const char* why) {
    signLog("Health: rebooting (%s)", why);
    SignLog::drain(32);  // If anyone's listening; the log keeps it anyway.
    sleep_ms(50);        // Let USB send it.
    watchdog_reboot(0, 0, 0);
    while (true) {
        tight_loop_contents();
    }
}

void Health::saveState(uint8_t mode, uint8_t brightness) {
    watchdog_hw->scratch[kStateReg] = kStateMagic | ((uint32_t)mode << 8) | brightness;
}

bool Health::savedState(uint8_t& mode, uint8_t& brightness) {
    uint32_t s = watchdog_hw->scratch[kStateReg];
    if ((s & 0xffff0000u) != kStateMagic) {
        return false;
    }
    mode = (uint8_t)(s >> 8);
    brightness = (uint8_t)s;
    return true;
}

const char* Health::core1Where() { return where; }

uint64_t Health::usSinceCore1Beat() {
    uint64_t beat = core1BeatUs;
    return beat == 0 ? 0 : time_us_64() - beat;
}

uint32_t Health::stuckReboots() { return stuck; }

const char* Health::bootReason() { return reason; }

}  // namespace sign
