#include "ModeController.h"

#include "pico/aon_timer.h"
#include "pico/time.h"
#include "SignClock.h"
#include "SignHealth.h"
#include "SignLog.h"

ModeController::ModeController(Canvas* canvas, const SignFonts& fonts,
                               RandomAnimator* vibeAnimator, Mailbox* mailbox)
    : clockAnimation(canvas, fonts),
      meetingAnimation(canvas, fonts),
      darkAnimation(canvas),
      animator(canvas),
      canvas(canvas),
      vibeAnimator(vibeAnimator),
      mailbox(mailbox) {
    animator.add((int)SignMode::Clock, &clockAnimation);
    animator.add((int)SignMode::Meeting, &meetingAnimation);
    animator.add((int)SignMode::Dark, &darkAnimation);
    setMode(SignMode::Dark);
}

void ModeController::handleMessage(const SignMessage& msg) {
    switch (msg.type) {
        case MessageType::SetTime:
            sign::SignClock::set(msg.localEpochSeconds,
                                 msg.timeFrom == TimeFrom::Ntp      ? "NTP"
                                 : msg.timeFrom == TimeFrom::Serial ? "the console"
                                                                    : "the laptop");
            // Redraw now, not up to a second from now.
            if (mode == SignMode::Clock) {
                clockAnimation.init();
            }
            break;

        case MessageType::Weather: {
            WeatherInfo info;
            info.condition = msg.weatherCondition;
            info.currentTempF = msg.weatherCurrentTempF;
            info.highTempF = msg.weatherHighTempF;
            info.lowTempF = msg.weatherLowTempF;
            info.valid = true;
            clockAnimation.setWeather(info);
            break;
        }

        case MessageType::ClockMode:
            clockAnimation.setShowWeather(msg.clockShowWeather);
            setMode(SignMode::Clock);
            break;

        case MessageType::MeetingMode:
            meetingAnimation.configure(
                msg.meetingDurationMinutes, msg.meetingParticipantName,
                msg.meetingTzOffsetMinutes, msg.meetingStyle);
            meetingEndTimeUs =
                time_us_64() +
                (uint64_t)msg.meetingDurationMinutes * 60ull * 1000000ull;
            setMode(SignMode::Meeting);
            break;

        case MessageType::VibeMode:
            setMode(SignMode::Vibe);
            break;

        case MessageType::GoDark:
            setMode(SignMode::Dark);
            break;

        case MessageType::Command:
            // main() hands these to the console, not to us.
            break;
    }
}

void ModeController::step() {
    if (mode == SignMode::Meeting && time_us_64() >= meetingEndTimeUs) {
        // The meeting's stated duration has elapsed with no follow-up
        // message; fall back to the clock rather than sitting on stale
        // meeting info indefinitely.
        setMode(SignMode::Clock);
    }

    if (mode == SignMode::Vibe && !mailbox->isConnected() &&
        mailbox->microsSinceDisconnected() >= kVibeFallbackAfterDisconnectUs) {
        // Nobody's been around to change it for a while; fall back to the
        // clock rather than looping Vibe Mode's animations indefinitely with
        // no laptop attached. Deliberately doesn't touch Dark Mode -- "Go
        // Dark" is an explicit instruction, and a BLE hiccup (or the laptop
        // just being asleep) shouldn't quietly turn the lights back on.
        sign::signLog(
            "Vibe Mode has been running unattended for %llu seconds; falling "
            "back to Clock Mode",
            mailbox->microsSinceDisconnected() / 1000000ull);
        setMode(SignMode::Clock);
    }

    switch (mode) {
        case SignMode::Vibe:
            vibeAnimator->step();
            break;
        default:
            animator.step();
            break;
    }
}

void ModeController::setMode(SignMode newMode) {
    if (newMode == mode) {
        return;
    }
    mode = newMode;
    sign::signLog("Mode: %s", modeName(mode));
    saveState();
    animator.set((int)mode);
    if (mode == SignMode::Vibe) {
        vibeAnimator->init();
    }
}

void ModeController::addSaver(SignMode saverMode, Animation* saver) {
    animator.add((int)saverMode, saver);
}

void ModeController::saveState() {
    // A meeting can't be rebuilt after a reboot (its name and length are
    // gone), so it comes back as the clock.
    SignMode keep = mode == SignMode::Meeting ? SignMode::Clock : mode;
    sign::Health::saveState((uint8_t)keep, canvas->getBrightness());
}

void ModeController::restoreState() {
    uint8_t m, b;
    if (!sign::Health::savedState(m, b) || m > (uint8_t)SignMode::Last) {
        return;
    }
    canvas->setBrightness(b);
    sign::signLog("Mode: back as it was before the reboot (%s, brightness %u)",
                  modeName((SignMode)m), b);
    setMode((SignMode)m);
}

const char* ModeController::modeName(SignMode m) {
    switch (m) {
        case SignMode::Clock:
            return "clock";
        case SignMode::Meeting:
            return "meeting";
        case SignMode::Vibe:
            return "vibe";
        case SignMode::Dark:
            return "dark";
        case SignMode::Drips:
            return "drips";
        case SignMode::Snake:
            return "snake";
        case SignMode::Tetris:
            return "tetris";
        case SignMode::Dali:
            return "dali";
        case SignMode::Sand:
            return "sand";
        case SignMode::Hourglass:
            return "hourglass";
    }
    return "?";
}

Animator* ModeController::currentAnimator() {
    if (mode == SignMode::Vibe) {
        return vibeAnimator;
    }
    return &animator;
}
