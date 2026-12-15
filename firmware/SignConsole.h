#pragma once

#include <stddef.h>
//
// The sign's serial console: type a command and Enter on the USB serial port
// (`?` for help). Everything the laptop app can do, plus status, the log,
// brightness and a reboot, so the sign can be driven and checked with no
// laptop app running. Commands go through the same ModeController path as the
// Bluetooth messages.

#include "Canvas.h"
#include "Mailbox.h"
#include "ModeController.h"

namespace sign {

class SignConsole {
   public:
    SignConsole(ModeController* controller, Canvas* canvas, Mailbox* mailbox)
        : controller(controller), canvas(canvas), mailbox(mailbox) {}

    /// @brief Core 0, once a frame: reads whatever's been typed, without
    /// waiting, and runs a command when a line is complete.
    void poll();

    /// @brief Runs one command line.
    void execute(char* line);

    /// @brief Runs a command line that came over Bluetooth or WiFi (`from`, a
    /// Mailbox::ReplyTo), and hands its output (everything it printed) back
    /// for core 1 to send to whoever sent it.
    void executeRemote(const char* text, uint8_t from);

    /// @brief Prints, to the serial port and, while running a Bluetooth
    /// command, into its reply.
    void say(const char* fmt, ...) __attribute__((format(printf, 2, 3)));

    /// @brief Prints the status (`S`).
    void printStatus();

   private:
    ModeController* controller;
    Canvas* canvas;
    Mailbox* mailbox;
    char line[64];
    int len = 0;
    char* capture = nullptr;  // The Bluetooth reply being built, if any.
    size_t captureLen = 0;
    uint8_t replyTo = 0;

    void help();
};

}  // namespace sign
