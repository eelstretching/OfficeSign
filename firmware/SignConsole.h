#pragma once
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

    /// @brief Prints the status (`S`).
    void printStatus();

   private:
    ModeController* controller;
    Canvas* canvas;
    Mailbox* mailbox;
    char line[64];
    int len = 0;

    void help();
};

}  // namespace sign
