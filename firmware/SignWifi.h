#pragma once
//
// WiFi for the sign, as a bonus: it's expected to come and go. The sign tries
// each network from firmware/wifi_secrets.cmake in turn (say home, then a
// phone hotspot), and if none is there it waits and tries again, backing off
// to every 5 minutes. While it's on:
//
// - NTP sets the clock (and the DS3231) when it joins and every 4 hours.
// - The console takes commands over TCP port 4244, one line at a time, with
//   each reply followed by the prompt "officesign> " (laptop_app's
//   `python -m officesign.cmd --host officesign.local status`, or nc).
// - It answers to officesign.local (mDNS).
//
// Bluetooth and USB serial work the same with or without it. Everything here
// runs on core 1, in the same async context as BTStack, from BTStack timers,
// so it never blocks (a join that hangs doesn't stop Bluetooth or the
// heartbeat).
//
// Built only when firmware/wifi_secrets.cmake names a network (SIGN_WIFI=1).

#include <stddef.h>

#include "Mailbox.h"

namespace sign {

class SignWifi {
   public:
    static constexpr uint16_t kCommandPort = 4244;

    /// @brief Core 1, once the radio is up and before BTStack's run loop
    /// starts: starts trying to join.
    static void start(Mailbox* mailbox);

    /// @brief Either core: one line on the WiFi's state, for S.
    static void status(char* buf, size_t size);
};

}  // namespace sign
