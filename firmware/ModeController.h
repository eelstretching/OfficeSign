#ifndef MODECONTROLLER_H
#define MODECONTROLLER_H

#pragma once

#include "Animator.h"
#include "MapAnimator.h"
#include "ClockWeatherAnimation.h"
#include "DarkAnimation.h"
#include "Mailbox.h"
#include "MeetingModeAnimation.h"
#include "RandomAnimator.h"
#include "SignMessage.h"

/// The sign's modes. Clock to Dark come from the laptop (SignMessage); the
/// screensavers (Drips, Snake, Tetris, Dali, Sand, Hourglass) are picked on the console (`g`), and
/// also play in Vibe's mix.
enum class SignMode : uint8_t {
    Clock = 0,
    Meeting = 1,
    Vibe = 2,
    Dark = 3,
    Drips = 4,
    Snake = 5,
    Tetris = 6,
    Dali = 7,
    Sand = 8,
    Hourglass = 9,
    Last = Hourglass,
};

/// @brief Owns one Animator per sign mode (Clock/Meeting/Dark) plus a
/// reference to the Vibe mode's RandomAnimator (built by main() from
/// existing animation building blocks), and switches which one gets step()'d
/// each frame in response to messages pulled from the Mailbox. Reuses the
/// existing Animator/Animation framework unchanged.
class ModeController {
   public:
    ModeController(Canvas* canvas, const SignFonts& fonts, RandomAnimator* vibeAnimator, Mailbox* mailbox);

    /// @brief Dispatches a decoded message: sets the RTC, caches weather,
    /// configures a mode's animation, and/or switches modes.
    void handleMessage(const SignMessage& msg);

    /// @brief Steps whichever mode is currently active. Call once per
    /// main-loop iteration.
    void step();

    void setMode(SignMode newMode);

    /// @brief Adds a screensaver to play when its mode is chosen.
    void addSaver(SignMode saverMode, Animation* saver);

    SignMode getMode() const { return mode; }
    static const char* modeName(SignMode m);

    /// @brief Saves the mode and brightness so a reboot comes back to them
    /// (SignHealth). Call after changing the brightness.
    void saveState();

    /// @brief After a reboot: goes back to the mode and brightness saveState
    /// kept, if there are any.
    void restoreState();

    /// @brief The animator drawing the current mode, for its frame stats.
    Animator* currentAnimator();

   private:
    SignMode mode = SignMode::Dark;

    ClockWeatherAnimation clockAnimation;
    MeetingModeAnimation meetingAnimation;
    DarkAnimation darkAnimation;

    MapAnimator animator;

    Canvas* canvas;

    RandomAnimator* vibeAnimator;

    Mailbox* mailbox;

    uint64_t meetingEndTimeUs = 0;

    // How long Vibe Mode runs unattended before falling back to the clock.
    // Comfortably outlasts the laptop app's own reconnect backoff (capped at
    // 30s) so a brief BLE blip doesn't cause a visible flicker back and
    // forth -- this only kicks in for a genuinely extended absence.
    static constexpr uint64_t kVibeFallbackAfterDisconnectUs = 60ull * 1000000ull;
};

#endif
