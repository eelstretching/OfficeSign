#include "MeetingModeAnimation.h"

#include <string.h>
#include <time.h>

#include "pico/aon_timer.h"
#include "pico/printf.h"
#include "pico/time.h"

#define S_IN_US 1000000ull

MeetingModeAnimation::MeetingModeAnimation(Canvas* canvas, const SignFonts& fonts)
    : Animation(canvas, nullptr), fonts(fonts) {
    fps = 10;  // smooth enough for the Fun-mode color cycle
}

void MeetingModeAnimation::configure(uint16_t newDurationMinutes, const char* newParticipantName,
                                      int16_t newTzOffsetMinutes, MeetingStyle newStyle) {
    durationMinutes = newDurationMinutes;
    tzOffsetMinutes = newTzOffsetMinutes;
    style = newStyle;
    strncpy(participantName, newParticipantName, kParticipantNameMaxLen);
    participantName[kParticipantNameMaxLen] = '\0';
}

void MeetingModeAnimation::init() {
    lastRenderUs = time_us_64();
    render();
}

bool MeetingModeAnimation::step() {
    uint64_t now = time_us_64();
    // Serious style only needs to redraw once/sec (the countdown-relevant
    // parts don't change faster than that); Fun style redraws every frame so
    // the accent color visibly cycles.
    bool dueForSecondTick = (now - lastRenderUs) >= S_IN_US;
    if (style == MeetingStyle::Fun || dueForSecondTick) {
        lastRenderUs = now;
        render();
    }
    return true;
}

RGB MeetingModeAnimation::accentColor() const {
    if (style == MeetingStyle::Fun) {
        // By the clock, not by frame count: 30 hue steps a second whatever
        // rate we're stepped at (one fixed 40 fps frame rate, PicoLEDs#10).
        RGB c;
        c.setHue((uint8_t)(time_us_64() / 33333));
        return c;
    }
    return RGB::SteelBlue;
}

void MeetingModeAnimation::render() {
    struct timespec ts;
    aon_timer_get_time(&ts);
    time_t theirSeconds = ts.tv_sec + (time_t)tzOffsetMinutes * 60;
    struct tm theirTm = {};
    gmtime_r(&theirSeconds, &theirTm);

    snprintf(durationBuf, sizeof(durationBuf), "%d MIN", durationMinutes);
    snprintf(theirTimeBuf, sizeof(theirTimeBuf), "THEIRS %02d:%02d", theirTm.tm_hour,
             theirTm.tm_min);

    // Top: who, in Spleen 8x16 (6x12, then 5x8, if the name is too long),
    // rows 19-28. Bottom: "30 MIN  THEIRS 14:00" in 6x12, rows 4-11.
    snprintf(detailBuf, sizeof(detailBuf), "%s  %s", durationBuf, theirTimeBuf);
    constexpr int kMargin = 2;
    uint room = canvas->getWidth() - 2 * kMargin;

    canvas->clear();
    Font* nameFont = SignFonts::fit(participantName, room, fonts.large, fonts.text, fonts.small);
    nameFont->render(canvas, participantName, kMargin, nameFont == fonts.large ? 19 : 20,
                     accentColor());
    Font* detailFont = SignFonts::fit(detailBuf, room, fonts.text, fonts.small);
    detailFont->render(canvas, detailBuf, kMargin, 4, RGB::White);
}
