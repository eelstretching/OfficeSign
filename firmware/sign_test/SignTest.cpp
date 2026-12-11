// SignTest: wiring and mapping checks for the office sign, driven over USB
// serial. Type a command and press Enter; ? for help.
//
//   n      counts: the panel on output k lights its first k LEDs (strip
//          order, from the panel's own pixel 0), so you can read the output
//          number off each panel. Board 1 (outputs 1-8) green, board 2 blue.
//   p k    output k's panel alone, all lit.
//   c      corners, through the canvas: each panel's bottom left red, top
//          right green, so a panel that's rotated or mirrored stands out.
//   x      the canvas: a white border round the whole sign and a line from
//          the bottom left corner to the top right.
//   o      all off.
//   b n    brightness (1-255, starts at 16).
//   ?      help.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Panel.h"
#include "PanelCanvas.h"
#include "SignLayout.h"
#include "pico/stdlib.h"

enum Mode { COUNTS, ONE_PANEL, CORNERS, CANVAS, OFF };

static Panel* byOutput[NUM_PANELS + 1];  // [1..NUM_PANELS]
static int outputX[NUM_PANELS + 1];
static int outputY[NUM_PANELS + 1];

static const char* rowName(int y) {
    static const char* const names[] = {"bottom", "2nd", "3rd", "top"};
    return y < 4 ? names[y] : "?";
}

static void printLayout() {
    printf("Outputs on the sign, seen from the front:\n");
    for (int y = PANELS_Y - 1; y >= 0; y--) {
        printf("   ");
        for (int x = 0; x < PANELS_X; x++) {
            printf(" %2d%s", kPanelOutput[y][x],
                   x == PANELS_X / 2 - 1 ? " |" : "");
        }
        printf("%s\n", y == PANELS_Y - 1 ? "   top" : (y == 0 ? "   bottom" : ""));
    }
}

static void printHelp() {
    printf("\nSignTest: %d panels of %dx%d, outputs on GP%d-GP%d\n", NUM_PANELS,
           PANEL_WIDTH, PANEL_HEIGHT, START_PIN, START_PIN + NUM_PANELS - 1);
    printf("  n      counts: output k's panel lights its first k LEDs\n");
    printf("  p k    output k's panel alone, all lit\n");
    printf("  c      corners: each panel bottom left red, top right green\n");
    printf("  x      canvas border and a bottom-left to top-right line\n");
    printf("  o      all off\n");
    printf("  b n    brightness 1-255\n");
    printf("  ?      this help\n");
    printLayout();
    printf("\n");
}

static void describe(Mode mode, int panel, int brightness) {
    switch (mode) {
        case COUNTS:
            printf("\n>>> COUNTS  (brightness %d)\n", brightness);
            printf("Each panel lights as many LEDs as its output number, from "
                   "its pixel 0\n(top left of the panel, going down the first "
                   "column). Green = board 1, blue = board 2.\n");
            printLayout();
            break;
        case ONE_PANEL:
            printf("\n>>> OUTPUT %d ALONE (GP%d): should be the %s panel, "
                   "column %d from the left\n",
                   panel, START_PIN + panel - 1, rowName(outputY[panel]),
                   outputX[panel] + 1);
            break;
        case CORNERS:
            printf("\n>>> CORNERS: every panel red at its bottom left, green "
                   "at its top right\n");
            break;
        case CANVAS:
            printf("\n>>> CANVAS: white border round the sign, line from the "
                   "bottom left corner to the top right\n");
            break;
        case OFF:
            printf("\n>>> OFF\n");
            break;
    }
}

static void draw(PanelCanvas& canvas, Mode mode, int panel) {
    canvas.clear();
    int w = canvas.getWidth();
    int h = canvas.getHeight();
    switch (mode) {
        case COUNTS:
            for (int k = 1; k <= NUM_PANELS; k++) {
                RGB color = k <= 8 ? RGB(0, 255, 0) : RGB(0, 0, 255);
                for (int i = 0; i < k; i++) {
                    byOutput[k]->putPixel(color, i);
                }
            }
            break;
        case ONE_PANEL:
            byOutput[panel]->fill(RGB(255, 255, 255));
            break;
        case CORNERS:
            for (int y = 0; y < PANELS_Y; y++) {
                for (int x = 0; x < PANELS_X; x++) {
                    int x0 = x * PANEL_WIDTH;
                    int y0 = y * PANEL_HEIGHT;
                    canvas.set(x0, y0, RGB(255, 0, 0));
                    canvas.set(x0 + PANEL_WIDTH - 1, y0 + PANEL_HEIGHT - 1,
                               RGB(0, 255, 0));
                }
            }
            break;
        case CANVAS:
            for (int x = 0; x < w; x++) {
                canvas.set(x, 0, RGB(255, 255, 255));
                canvas.set(x, h - 1, RGB(255, 255, 255));
                canvas.set(x, x * (h - 1) / (w - 1), RGB(255, 0, 0));
            }
            for (int y = 0; y < h; y++) {
                canvas.set(0, y, RGB(255, 255, 255));
                canvas.set(w - 1, y, RGB(255, 255, 255));
            }
            break;
        case OFF:
            break;
    }
    canvas.show();
}

int main() {
    stdio_init_all();
#ifdef LED_PROCESSOR_BOARD
    //
    // No radio here: keep the RM2 powered off.
    gpio_init(CYW43_DEFAULT_PIN_WL_REG_ON);
    gpio_set_dir(CYW43_DEFAULT_PIN_WL_REG_ON, GPIO_OUT);
    gpio_put(CYW43_DEFAULT_PIN_WL_REG_ON, false);
#endif
    sleep_ms(2000);

    PanelCanvas canvas(PANEL_WIDTH, PANEL_HEIGHT, PANELS_X, PANELS_Y);
    for (int y = 0; y < PANELS_Y; y++) {
        for (int x = 0; x < PANELS_X; x++) {
            int k = kPanelOutput[y][x];
            Panel* p = new Panel(START_PIN + k - 1, PANEL_WIDTH, PANEL_HEIGHT);
            byOutput[k] = p;
            outputX[k] = x;
            outputY[k] = y;
            canvas.addPanel(p, x, y);
        }
    }
    int brightness = 16;
    canvas.setBrightness(brightness);
    canvas.setup();

    Mode mode = COUNTS;
    int panel = 1;
    printHelp();
    describe(mode, panel, brightness);
    draw(canvas, mode, panel);

    char line[32];
    int len = 0;
    while (true) {
        int c = getchar_timeout_us(100000);
        if (c < 0) {
            //
            // Send the frame again now and then, in case a panel was
            // plugged in after it went out.
            draw(canvas, mode, panel);
            continue;
        }
        if (c != '\r' && c != '\n') {
            if (len < (int)sizeof(line) - 1 && c >= ' ' && c < 127) {
                line[len++] = (char)c;
            }
            continue;
        }
        line[len] = 0;
        len = 0;
        const char* arg = line + 1;
        while (*arg == ' ') {
            arg++;
        }
        switch (line[0]) {
            case 'n':
            case 'N':
                mode = COUNTS;
                break;
            case 'p':
            case 'P': {
                int k = atoi(arg);
                if (k < 1 || k > NUM_PANELS) {
                    printf("p needs an output from 1 to %d\n", NUM_PANELS);
                    continue;
                }
                mode = ONE_PANEL;
                panel = k;
                break;
            }
            case 'c':
            case 'C':
                mode = CORNERS;
                break;
            case 'x':
            case 'X':
                mode = CANVAS;
                break;
            case 'o':
            case 'O':
                mode = OFF;
                break;
            case 'b':
            case 'B': {
                int b = atoi(arg);
                if (b < 1 || b > 255) {
                    printf("b needs a brightness from 1 to 255\n");
                    continue;
                }
                brightness = b;
                canvas.setBrightness(brightness);
                break;
            }
            case 0:
                continue;
            default:
                printHelp();
                continue;
        }
        describe(mode, panel, brightness);
        draw(canvas, mode, panel);
    }
}
