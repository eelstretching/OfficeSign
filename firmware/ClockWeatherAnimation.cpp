#include "ClockWeatherAnimation.h"

#include "WeatherIcons.h"
#include "pico/aon_timer.h"
#include "pico/printf.h"
#include "pico/time.h"

#define S_IN_US 1000000ull

ClockWeatherAnimation::ClockWeatherAnimation(Canvas* canvas, const SignFonts& fonts)
    : Animation(canvas, nullptr),
      fonts(fonts),
      sunIcon(sun_xpm),
      cloudyIcon(cloudy_xpm),
      partlyCloudyIcon(partly_cloudy_xpm),
      rainIcon(rain_xpm),
      snowIcon(snow_xpm) {}

void ClockWeatherAnimation::init() {
    lastRenderUs = time_us_64();
    render();
}

bool ClockWeatherAnimation::step() {
    uint64_t now = time_us_64();
    if (now - lastRenderUs >= S_IN_US) {
        lastRenderUs = now;
        render();
    }
    return true;
}

void ClockWeatherAnimation::setWeather(const WeatherInfo& info) {
    weather = info;
    render();
}

void ClockWeatherAnimation::setShowWeather(bool show) {
    showWeather = show;
    render();
}

Xpm* ClockWeatherAnimation::iconFor(WeatherCondition condition) {
    switch (condition) {
        case WeatherCondition::Sunny:
            return &sunIcon;
        case WeatherCondition::Cloudy:
            return &cloudyIcon;
        case WeatherCondition::PartlyCloudy:
            return &partlyCloudyIcon;
        case WeatherCondition::Rain:
            return &rainIcon;
        case WeatherCondition::Snow:
            return &snowIcon;
    }
    return &sunIcon;
}

// Layout on the 128x32 sign (y = 0 is the bottom row; render() takes the
// text baseline). With weather: a 16 px icon in a fixed column on the left,
// then the time in Spleen 8x16 with the date in 6x12 beside it on top, and
// the weather in 8x16 underneath (6x12 if it's too wide), so the text's left
// edge doesn't jump around. Without weather: one big 16x32 clock, edge to edge.
void ClockWeatherAnimation::render() {
    struct tm tm = {};
    aon_timer_get_time_calendar(&tm);
    snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
    snprintf(dateBuf, sizeof(dateBuf), "%02d/%02d", tm.tm_mon + 1, tm.tm_mday);

    canvas->clear();
    const int width = static_cast<int>(canvas->getWidth());
    const int height = static_cast<int>(canvas->getHeight());

    if (!(showWeather && weather.valid)) {
        // Caps and digits are 20 px tall in 16x32: centre them.
        Font* big = SignFonts::fit(timeBuf, width, fonts.huge, fonts.large);
        int capHeight = big == fonts.huge ? 20 : 10;
        int x = (width - static_cast<int>(big->getWidth(timeBuf))) / 2;
        big->render(canvas, timeBuf, x, (height - capHeight) / 2, RGB::White);
        return;
    }

    constexpr int kIconSize = 16;
    constexpr int kIconMargin = 2;
    constexpr int kTextGap = 4;
    constexpr int kDateGap = 6;
    // Baselines: 8x16 digits are 10 px tall, so the top line fills rows
    // 19-28 and the bottom line rows 3-12, 3 px from each edge.
    constexpr int kTopBaseline = 19;
    constexpr int kBottomBaseline = 3;

    int textX = kIconMargin + kIconSize + kTextGap;
    uint room = static_cast<uint>(width - textX);
    iconFor(weather.condition)->render(canvas, kIconMargin, (height - kIconSize) / 2);

    fonts.large->render(canvas, timeBuf, textX, kTopBaseline, RGB::White);
    int dateX = textX + static_cast<int>(fonts.large->getWidth(timeBuf)) + kDateGap;
    if (dateX + static_cast<int>(fonts.text->getWidth(dateBuf)) <= width) {
        fonts.text->render(canvas, dateBuf, dateX, kTopBaseline, RGB(150, 150, 150));
    }

    // "\xB0" is the degree sign (Latin-1 176, in every Spleen size we use).
    snprintf(weatherBuf, sizeof(weatherBuf), "%d\xB0" "F H%d L%d", weather.currentTempF,
             weather.highTempF, weather.lowTempF);
    Font* wf = SignFonts::fit(weatherBuf, room, fonts.large, fonts.text, fonts.small);
    wf->render(canvas, weatherBuf, textX, kBottomBaseline, RGB::Cyan);
}
