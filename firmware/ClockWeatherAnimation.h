#ifndef CLOCKWEATHERANIMATION_H
#define CLOCKWEATHERANIMATION_H

#pragma once

#include "Animation.h"
#include "SignMessage.h"
#include "SignFonts.h"
#include "savers/DaliClock.h"
#include "Xpm.h"

/// @brief Info cached from the most recent WEATHER message.
struct WeatherInfo {
    WeatherCondition condition = WeatherCondition::Sunny;
    int16_t currentTempF = 0;
    int16_t highTempF = 0;
    int16_t lowTempF = 0;
    bool valid = false;
};

/// @brief The sign's default "Clock Mode" display: current date/time (from
/// the RTC, as set by the most recent SET_TIME message), optionally with the
/// most recently received weather overlaid. Evolution of the CampSign
/// example's TimeAnimation/DataAnimation, updated for the current SimpleFont
/// API. Persists forever once started -- step() always returns true, so the
/// wrapping Animator never rotates it out on its own.
class ClockWeatherAnimation : public Animation {
   public:
    ClockWeatherAnimation(Canvas* canvas, const SignFonts& fonts);

    void init() override;
    bool step() override;

    void setWeather(const WeatherInfo& info);
    void setShowWeather(bool show);

   private:
    SignFonts fonts;
    WeatherInfo weather;
    bool showWeather = true;
    uint64_t lastRenderUs = 0;

    char timeBuf[32];
    char dateBuf[16];
    sign::DaliText timeText;  // The time melts from one second to the next.
    char weatherBuf[40];

    // One Xpm per WeatherCondition, parsed once up front (see
    // WeatherIcons.h) rather than re-parsed every render() call.
    Xpm sunIcon;
    Xpm cloudyIcon;
    Xpm partlyCloudyIcon;
    Xpm rainIcon;
    Xpm snowIcon;

    void render();
    Xpm* iconFor(WeatherCondition condition);
};

#endif
