#include "SignConsole.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "SignClock.h"
#include "SignHealth.h"
#include "SignLog.h"
#if SIGN_WIFI
#include "SignWifi.h"
#endif
#include "pico/aon_timer.h"
#include "pico/stdlib.h"
#include "sign_version.h"

namespace sign {

static const char* skipSpaces(const char* s) {
    while (*s == ' ') {
        s++;
    }
    return s;
}

void SignConsole::say(const char* fmt, ...) {
    char buf[1024];  // help is one say()
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    size_t len = (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1;
    fputs(buf, stdout);
    if (capture != nullptr && captureLen < Mailbox::kReplyMax) {
        size_t room = Mailbox::kReplyMax - captureLen;
        size_t take = len < room ? len : room;
        memcpy(capture + captureLen, buf, take);
        captureLen += take;
    }
}

static void logLine(const char* line, void* ctx) {
    static_cast<SignConsole*>(ctx)->say("%s\n", line);
}

void SignConsole::executeRemote(const char* text, uint8_t from) {
    static char reply[Mailbox::kReplyMax];
    char copy[kCommandMaxLen + 1];
    strncpy(copy, text, kCommandMaxLen);
    copy[kCommandMaxLen] = 0;
    printf("(%s) %s\n", from == Mailbox::Tcp ? "wifi" : "bluetooth", copy);
    replyTo = from;
    capture = reply;
    captureLen = 0;
    execute(copy);
    capture = nullptr;
    if (captureLen == 0) {
        reply[captureLen++] = '\n';
    } else if (captureLen == Mailbox::kReplyMax) {
        static const char kCut[] = "\n(cut: see the rest on the serial port)\n";
        memcpy(reply + captureLen - (sizeof kCut - 1), kCut, sizeof kCut - 1);
    }
    mailbox->postReply((Mailbox::ReplyTo)from, reply, captureLen);
}

void SignConsole::poll() {
    int c;
    while ((c = getchar_timeout_us(0)) != PICO_ERROR_TIMEOUT) {
        if (c == '\r' || c == '\n') {
            if (len > 0) {
                line[len] = 0;
                printf("\n");
                execute(line);
                len = 0;
            }
        } else if (c == '\b' || c == 0x7f) {
            if (len > 0) {
                len--;
                printf("\b \b");
            }
        } else if (isprint(c) && len < (int)sizeof(line) - 1) {
            line[len++] = (char)c;
            putchar(c);  // Echo, so you can see what you typed.
        }
    }
}

void SignConsole::help() {
    say(
        "OfficeSign commands (then Enter):\n"
        "  ?                 this help\n"
        "  S                 status: mode, time, Bluetooth, health, build\n"
        "  L                 the log, including the lines before the last reboot\n"
        "  b [n]             brightness 1-255 (no n: show it)\n"
        "  c [0]             clock (c 0: without the weather)\n"
        "  v                 vibe mode\n"
        "  d                 go dark\n"
        "  g <d|s|t|m|p|h>   screensaver: drips, snake (plays itself), sideways tetris,\n"
        "                    melting (Dali) clock, sand clock (HH:MM:SS, fast),\n"
        "                    hourglass (HH:MM, slow pour once a minute)\n"
        "  m <min> <name>    meeting mode, serious (f <min> <name>: fun)\n"
        "  w <s|c|p|r|n> <now> <high> <low>\n"
        "                    weather: sunny/cloudy/partly/rain/snow, degrees F\n"
        "  t YYYY-MM-DD HH:MM[:SS]  set the clock (local time; saved in the DS3231)\n"
        "  r                 reboot (comes back in the same mode)\n");
}

void SignConsole::printStatus() {
    say("OfficeSign build %s (%s)\n", SIGN_BUILD_VERSION, SIGN_BUILD_DATE);
    say("Mode: %s, brightness %u\n", ModeController::modeName(controller->getMode()),
           canvas->getBrightness());
    struct tm tm = {};
    aon_timer_get_time_calendar(&tm);
    say("Time: %04d-%02d-%02d %02d:%02d:%02d, %s\n", tm.tm_year + 1900, tm.tm_mon + 1,
           tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, SignClock::status());
    if (mailbox->isConnected()) {
        say("Bluetooth: laptop connected\n");
    } else {
        say("Bluetooth: no laptop (for %llu s)\n",
               (unsigned long long)(mailbox->microsSinceDisconnected() / 1000000));
    }
#if SIGN_WIFI
    char wifi[160];
    SignWifi::status(wifi, sizeof wifi);
    say("WiFi: %s\n", wifi);
#else
    say("WiFi: not built in (no firmware/wifi_secrets.cmake)\n");
#endif
    if (mailbox->droppedCount() > 0) {
        say("Messages dropped (queue full): %lu\n", (unsigned long)mailbox->droppedCount());
    }
    uint64_t since = Health::usSinceCore1Beat();
    say("Core 1: %s, last beat %llu ms ago\n", Health::core1Where(),
           (unsigned long long)(since / 1000));
    say("Boot: %s, up %llu s, stuck-core reboots in a row %lu\n", Health::bootReason(),
           (unsigned long long)(time_us_64() / 1000000), (unsigned long)Health::stuckReboots());
    Animator* a = controller->currentAnimator();
    say("Frames: %u at %d fps, %u missed, frame %.0f us, show %.0f us\n", a->getFrameCount(),
           a->getFPS(), a->getMissedFrames(), a->getAverageFrameTimeUS(),
           a->getAverageShowTimeUS());
}

static bool parseWeather(char c, WeatherCondition& out) {
    switch (c) {
        case 's':
            out = WeatherCondition::Sunny;
            return true;
        case 'c':
            out = WeatherCondition::Cloudy;
            return true;
        case 'p':
            out = WeatherCondition::PartlyCloudy;
            return true;
        case 'r':
            out = WeatherCondition::Rain;
            return true;
        case 'n':
            out = WeatherCondition::Snow;
            return true;
    }
    return false;
}

void SignConsole::execute(char* text) {
    const char* p = skipSpaces(text);
    char cmd = *p;
    if (cmd == 0) {
        return;
    }
    const char* arg = skipSpaces(p + 1);
    SignMessage msg;

    switch (cmd) {
        case '?':
        case 'h':
            help();
            return;

        case 'S':
        case 's':
            printStatus();
            return;

        case 'L':
        case 'l':
            SignLog::dump(logLine, this);
            return;

        case 'b': {
            if (*arg == 0) {
                say("Brightness %u\n", canvas->getBrightness());
                return;
            }
            int b = atoi(arg);
            if (b < 1 || b > 255) {
                say("Brightness is 1-255\n");
                return;
            }
            canvas->setBrightness((uint8_t)b);
            controller->saveState();
            say("Brightness %d\n", b);
            return;
        }

        case 'c':
            msg.type = MessageType::ClockMode;
            msg.clockShowWeather = *arg != '0';
            break;

        case 'v':
            msg.type = MessageType::VibeMode;
            break;

        case 'd':
            msg.type = MessageType::GoDark;
            break;

        case 'g': {
            SignMode m;
            switch (*arg) {
                case 'd':
                    m = SignMode::Drips;
                    break;
                case 's':
                    m = SignMode::Snake;
                    break;
                case 't':
                    m = SignMode::Tetris;
                    break;
                case 'm':
                    m = SignMode::Dali;
                    break;
                case 'p':
                    m = SignMode::Sand;
                    break;
                case 'h':
                    m = SignMode::Hourglass;
                    break;
                default:
                    say("Usage: g <d|s|t|m|p|h> (drips, snake, tetris, melting clock, sand clock,\n"
                        "       hourglass)\n");
                    return;
            }
            controller->setMode(m);
            say("OK\n");
            return;
        }

        case 'm':
        case 'f': {
            char* end;
            long minutes = strtol(arg, &end, 10);
            const char* name = skipSpaces(end);
            if (end == arg || minutes < 1 || minutes > 600 || *name == 0) {
                say("Usage: %c <minutes> <name>\n", cmd);
                return;
            }
            msg.type = MessageType::MeetingMode;
            msg.meetingDurationMinutes = (uint16_t)minutes;
            msg.meetingStyle = cmd == 'f' ? MeetingStyle::Fun : MeetingStyle::Serious;
            strncpy(msg.meetingParticipantName, name, kParticipantNameMaxLen);
            msg.meetingParticipantName[kParticipantNameMaxLen] = 0;
            break;
        }

        case 'w': {
            int now, high, low;
            char c;
            if (sscanf(arg, "%c %d %d %d", &c, &now, &high, &low) != 4 ||
                !parseWeather(c, msg.weatherCondition)) {
                say("Usage: w <s|c|p|r|n> <now> <high> <low>\n");
                return;
            }
            msg.type = MessageType::Weather;
            msg.weatherCurrentTempF = (int16_t)now;
            msg.weatherHighTempF = (int16_t)high;
            msg.weatherLowTempF = (int16_t)low;
            break;
        }

        case 't': {
            int y, mo, d, h, mi, s = 0;
            int n = sscanf(arg, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s);
            if (n < 5 || y < 2000 || y > 2199 || mo < 1 || mo > 12 || d < 1 || d > 31 ||
                h > 23 || mi > 59 || s > 59) {
                say("Usage: t YYYY-MM-DD HH:MM[:SS]\n");
                return;
            }
            struct tm tm = {};
            tm.tm_year = y - 1900;
            tm.tm_mon = mo - 1;
            tm.tm_mday = d;
            tm.tm_hour = h;
            tm.tm_min = mi;
            tm.tm_sec = s;
            // The sign's clock is local time stored as if it were UTC, so
            // there's no time zone to apply. mktime() works in the C
            // library's zone, which is UTC here (nothing sets TZ).
            msg.type = MessageType::SetTime;
            msg.localEpochSeconds = (int64_t)mktime(&tm);
            msg.timeFrom = TimeFrom::Serial;
            break;
        }

        case 'r':
            say("Rebooting; back in a few seconds in the same mode\n");
            if (capture != nullptr) {
                // Remote: let core 1 send that before we go.
                mailbox->postReply((Mailbox::ReplyTo)replyTo, capture, captureLen);
                sleep_ms(300);
            }
            Health::reboot(capture == nullptr        ? "r on the serial port"
                           : replyTo == Mailbox::Tcp ? "r over WiFi"
                                                     : "r over Bluetooth");

        default:
            say("Unknown command '%c' (? for help)\n", cmd);
            return;
    }

    controller->handleMessage(msg);
    say("OK\n");
}

}  // namespace sign
