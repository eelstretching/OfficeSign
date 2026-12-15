#include <stdlib.h>

#include "ArrayColorMap.h"
#include "BDFFont.h"
#include "BluetoothServer.h"
#include "BtReadySignal.h"
#include "Direction.h"
#include "FireworkWipe.h"
#include "Mailbox.h"
#include "ModeController.h"
#include "PacWipe.h"
#include "Panel.h"
#include "PanelCanvas.h"
#include "RainbowWipe.h"
#include "RandomAnimator.h"
#include "ScrollWipe.h"
#include "SignClock.h"
#include "SignConsole.h"
#include "SignHealth.h"
#include "SignFonts.h"
#include "SignLog.h"
#include "savers/DaliClock.h"
#include "savers/Drips.h"
#include "savers/SandClock.h"
#include "savers/SideTetris.h"
#include "savers/Snake.h"
#include "pico/aon_timer.h"
#include "pico/flash.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include <Marquees.h>
#include <Icicles.h>

// The panel grid and which output drives each panel.
#include "SignLayout.h"
#include "spleen_16x32_font.h"
#include "spleen_5x8_font.h"
#include "spleen_6x12_font.h"
#include "spleen_8x16_font.h"

static Mailbox gMailbox;

// The sign faces a desk from a few feet away: 64 is too bright to look at.
// Boot and the boot splash are at this; `b` changes it (and a reboot keeps
// what `b` set).
static constexpr uint8_t kBootBrightness = 4;

// How long core 0 waits for core 1 to bring the radio up before deciding
// it's hung. A healthy bring-up takes well under a second.
static constexpr uint32_t kRadioReadyTimeoutMs = 15000;

// cyw43 + all of BTStack (HCI/L2CAP/SM/ATT) plus our own packet handlers run
// on core 1's stack, and need more than the 4KB the default
// multicore_launch_core1() stack is limited to (it lives in SCRATCH_X, a
// fixed-size SRAM bank -- PICO_CORE1_STACK_SIZE can't push it past that).
// Give core 1 its own stack in regular SRAM instead, where it isn't
// bank-limited.
alignas(8) static uint32_t core1Stack[2048];  // 8 KB

static void core1Entry() {
    BluetoothServer server(&gMailbox);
    server.run();  // never returns
}

int main() {
    stdio_init_all();
    sign::SignLog::init();
    sign::Health::init();
    sign::signLog("OfficeSign starting (%s); ? for help", sign::Health::bootReason());

    // The time: from the DS3231 on the processor board if it has a good one,
    // else 1970 until the laptop (or `t`) sets it.
    sign::SignClock::start();

    // Core 1 brings up BTStack, which persists its link keys/device DB to
    // flash (see NVM_NUM_LINK_KEYS etc. in btstack_config.h) via
    // flash_safe_execute(). That call needs the *other* core (us) to already
    // be registered as a lockout victim, or it asserts deep in pico_flash
    // the first time BTStack touches flash -- register before core 1 ever
    // gets a chance to.
    flash_safe_execute_core_init();

    // Core 1 will bring up cyw43/BTStack, which needs to claim a specific
    // PIO1 state machine. We must not let the LED renderer's "claim any free
    // state machine" logic race that, so core 0 waits here until core 1
    // signals it's done.
    BtReadySignal::claim();
    multicore_launch_core1_with_stack(core1Entry, core1Stack, sizeof(core1Stack));
    if (!BtReadySignal::waitForReady(kRadioReadyTimeoutMs)) {
        // Core 1 hung bringing the radio up. Reboot (a few times at most); if
        // it's given up on that, go on: the renderer might take the radio's
        // state machine, but core 1 isn't using it anyway.
        sign::Health::core1Stuck("radio bring-up never finished");
    }
    sign::SignLog::drain(16);

    // Build the panel grid for the sign. Each Panel is one pin's worth of
    // zig-zag-wired LEDs forming a PANEL_WIDTH x PANEL_HEIGHT block; the
    // PanelCanvas arranges them into one PANELS_X x PANELS_Y addressable
    // surface. See PicoLEDs/examples/PanelTest/PanelTest.cpp for the reference usage.
    PanelCanvas canvas(PANEL_WIDTH, PANEL_HEIGHT, PANELS_X, PANELS_Y);
    for (int y = 0; y < PANELS_Y; y++) {
        for (int x = 0; x < PANELS_X; x++) {
            int pin = START_PIN + kPanelOutput[y][x] - 1;
            canvas.addPanel(new Panel(pin, PANEL_WIDTH, PANEL_HEIGHT), x, y);
        }
    }
    canvas.setup();
    canvas.setBrightness(kBootBrightness);
    canvas.clear();
    canvas.show();

    BDFFont small(font_spleen_5x8);
    BDFFont text(font_spleen_6x12);
    BDFFont large(font_spleen_8x16);
    BDFFont huge(font_spleen_16x32);
    SignFonts fonts;
    fonts.small = &small;
    fonts.text = &text;
    fonts.large = &large;
    fonts.huge = &huge;
    // Melting clock digits (a few KB of runs each, so on the heap).
    fonts.daliLarge = new sign::DaliFace(font_spleen_8x16);
    fonts.daliHuge = new sign::DaliFace(font_spleen_16x32, 28, true);

    const char* splash = "Secret Collect!";
    large.render(&canvas, splash,
                 (static_cast<int>(canvas.getWidth()) - static_cast<int>(large.getWidth(splash))) / 2,
                 11, RGB::Green);
    canvas.show();
    sleep_ms(2000);

    // From here core 0 draws a frame every 25 ms, so a hung core 0 reboots.
    sign::Health::startWatchdog();

    // Vibe Mode: a reasonable starting playlist built from existing
    // animation building blocks, following the same pattern CampSign uses
    // for its transition wipes. Easy to extend/edit once it's running.
    ArrayColorMap vibeColors({RGB::Red, RGB::Orange, RGB::Yellow, RGB::Green,
                              RGB::Blue, RGB::Indigo, RGB::Violet, RGB::Gold});
    uint8_t rgbwgColors[] = {0, 1, 2, 3, 4};

    RandomAnimator vibeAnimator(&canvas, 30);

    Marquees fancyMarq(&canvas, &vibeColors, 5, rgbwgColors, 20, RIGHT,
                       canvas.getHeight());
    fancyMarq.setName("FMarq");
    fancyMarq.setFPS(40);
    vibeAnimator.addTimed(&fancyMarq, 20000);

    uint8_t rgColors[] = {3, 4};
    Marquees rgMarq(&canvas, &vibeColors, 2, rgColors, 25, RIGHT,
                    canvas.getHeight());
    rgMarq.setName("RGMarq");
    vibeAnimator.addTimed(&rgMarq, 30000);

    ArrayColorMap icicleMap(8);
    Icicles icicles(&canvas, &icicleMap, 6, 6, RGB(0, 255, 0));
    icicles.setName("Icicles");
    vibeAnimator.addTimed(&icicles, 20000);

    // The screensavers: in Vibe's mix, and on their own with `g`. Made with
    // new, not as locals: main()'s frame is on core 0's small stack.
    sign::Drips* drips = new sign::Drips(&canvas);
    sign::Snake* snake = new sign::Snake(&canvas);
    sign::SideTetris* tetris = new sign::SideTetris(&canvas);
    sign::DaliClock* dali = new sign::DaliClock(&canvas, fonts.daliHuge);
    sign::SandClock* sand = new sign::SandClock(&canvas, fonts.daliHuge);
    sign::SandClock* hourglass = new sign::SandClock(&canvas, fonts.daliHuge, true);
    vibeAnimator.addTimed(drips, 30000);
    vibeAnimator.addTimed(snake, 60000);
    vibeAnimator.addTimed(tetris, 60000);
    vibeAnimator.addTimed(dali, 30000);
    vibeAnimator.addTimed(sand, 30000);
    vibeAnimator.addTimed(hourglass, 60000);

    // ModeController boots into SignMode::Dark itself (see ModeController.h)
    // and clears the canvas as part of construction, so the sign starts dark
    // until the laptop app sends a mode-switching message.
    ModeController controller(&canvas, fonts, &vibeAnimator, &gMailbox);
    controller.addSaver(SignMode::Drips, drips);
    controller.addSaver(SignMode::Snake, snake);
    controller.addSaver(SignMode::Tetris, tetris);
    controller.addSaver(SignMode::Dali, dali);
    controller.addSaver(SignMode::Sand, sand);
    controller.addSaver(SignMode::Hourglass, hourglass);
    // After a reboot (watchdog, stuck core 1, `r`), go back to what it was
    // showing; after a power cut, start dark as always.
    controller.restoreState();
    sign::SignConsole console(&controller, &canvas, &gMailbox);

    while (true) {
        SignMessage msg;
        while (gMailbox.take(msg)) {
            if (msg.type == MessageType::Command) {
                console.executeRemote(msg.commandText, msg.commandFrom);
            } else {
                controller.handleMessage(msg);
            }
        }
        console.poll();
        controller.step();  // Waits for the next 25 ms frame.
        sign::SignLog::drain(4);
        sign::Health::watch();
    }
}
