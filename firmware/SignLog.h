#pragma once
//
// The sign's log. Either core can log, from anywhere, and a log call never
// blocks and never touches stdio or USB: it copies the line, with its time
// and core, into a ring of recent lines in RAM. Core 0 prints the ring over
// the serial port between frames (SignLog::drain), holding lines while no
// terminal is connected instead of throwing them away.
//
// The ring lives in RAM that a reboot doesn't clear, so after a watchdog or
// stuck-core reboot the new boot prints the lines that led up to it first,
// marked as being from before the reboot. `L` prints the whole ring.

#include <stdint.h>

namespace sign {

/// @brief Logs one line, printf style (a trailing newline is optional). Safe
/// on either core, in or out of interrupts; never waits for the serial port.
void signLog(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

class SignLog {
   public:
    /// @brief Sets the ring up, keeping what the last boot left in it. Call
    /// once on core 0 before core 1 starts (main() does).
    static void init();

    /// @brief Core 0: prints up to `most` lines that haven't been printed
    /// yet, if a terminal is connected.
    static void drain(int most);

    /// @brief Where dump sends each line (without a newline), if not to the
    /// serial port.
    typedef void (*LineSink)(const char* line, void* ctx);

    /// @brief Core 0: prints every line in the ring, oldest first, to the
    /// serial port or to sink.
    static void dump(LineSink sink = nullptr, void* ctx = nullptr);
};

}  // namespace sign
