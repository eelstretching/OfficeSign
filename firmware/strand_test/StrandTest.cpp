// StrandTest: finds an output that shows another output's data (the MegaTree's
// strand 8 copying strand 7), indoors on the office sign.
//
// Every output is driven through PicoLEDs' parallel renderer, the same way the
// show drives the tree: groups of 8 pins, one PIO state machine each. Each
// output is a plain strip of STRAND_LEN pixels, so the panel wiring doesn't
// matter: every pattern here is per output.
//
// Modes (type a key; ? for help):
//   c  colors: output 1 red, 2 green, 3 blue, 4 red, ... A copy shows as two
//      of a color side by side. The first output of each group of 8 starts
//      with 8 white pixels.
//   n  numbers: output k lights its first k pixels, in its color. A copy
//      shows its neighbor's count, which says whose data it's getting.
//   d  drips: every output its own random drip, at its own random speed and
//      color. No two outputs should ever match; two that do are a copy.
//   k+Enter  output k alone, white, the rest dark.
//   +/-  brightness. p  print which output is which. ?  help.
#include <stdio.h>
#include <stdlib.h>

#include "Canvas.h"
#include "Strip.h"
#include "pico/rand.h"
#include "pico/stdlib.h"

#ifndef START_PIN
#ifdef LED_PROCESSOR_BOARD
#define START_PIN 0
#else
#define START_PIN 2
#endif
#endif
#ifndef NUM_OUTPUTS
#ifdef LED_PROCESSOR_BOARD
#define NUM_OUTPUTS 32
#else
#define NUM_OUTPUTS 16
#endif
#endif
// One 32x8 panel per output.
#ifndef STRAND_LEN
#define STRAND_LEN 256
#endif
#define FPS 40

static const RGB kColors[] = {RGB(255, 0, 0), RGB(0, 255, 0), RGB(0, 0, 255)};
static const char* const kColorNames[] = {"red", "green", "blue"};

enum Mode { COLORS, NUMBERS, DRIPS, SOLO };
static const char* const kModeNames[] = {"COLORS", "NUMBERS", "DRIPS", "SOLO"};

struct Drip {
    int pos;
    int len;
    int speed;  // frames per pixel
    int wait;
    RGB color;
};

static Drip drips[NUM_OUTPUTS];

static void newDrip(Drip& d) {
    static const RGB colors[] = {RGB(255, 0, 0),   RGB(0, 255, 0),
                                 RGB(0, 0, 255),   RGB(255, 255, 255),
                                 RGB(255, 160, 0), RGB(160, 0, 255)};
    d.pos = -(int)(get_rand_32() % 60);
    d.len = 4 + (int)(get_rand_32() % 12);
    d.speed = 1 + (int)(get_rand_32() % 4);
    d.wait = 0;
    d.color = colors[get_rand_32() % 6];
}

static void printTable() {
    printf("Output (GP, renderer group/slot, output board/terminal), color:\n");
    for (int i = 0; i < NUM_OUTPUTS; i++) {
        printf("  %2d GP%-2d g%d/s%d b%d/t%d %-5s%s", i + 1, START_PIN + i,
               i / 8 + 1, i % 8 + 1, i / 8 + 1, i % 8 + 1, kColorNames[i % 3],
               i % 2 == 1 ? "\n" : "   ");
    }
    if (NUM_OUTPUTS % 2 == 1) {
        printf("\n");
    }
}

static void printHelp() {
    printf("\nStrandTest: %d outputs on GP%d-GP%d, %d pixels each, groups of 8\n",
           NUM_OUTPUTS, START_PIN, START_PIN + NUM_OUTPUTS - 1, STRAND_LEN);
    printf("  c        colors: red, green, blue, ... by output (start: white on\n"
           "           the first of each 8); a copy = two of a color together\n");
    printf("  n        numbers: output k lights its first k pixels; a copy shows\n"
           "           its neighbor's count\n");
    printf("  d        drips: a random drip on every output, none alike; two\n"
           "           that match are a copy\n");
    printf("  k Enter  output k (1-%d) alone, white\n", NUM_OUTPUTS);
    printf("  + / -    brightness\n");
    printf("  p        which output is which\n");
    printf("  ?        this help\n\n");
}

static void announce(Mode mode, int solo, int brightness) {
    if (mode == SOLO) {
        printf("\n>>> OUTPUT %d ALONE (GP%d, group %d slot %d)  brightness %d\n",
               solo, START_PIN + solo - 1, (solo - 1) / 8 + 1,
               (solo - 1) % 8 + 1, brightness);
    } else {
        printf("\n>>> %s  brightness %d\n", kModeNames[mode], brightness);
    }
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

    Canvas canvas(STRAND_LEN);
    for (int i = 0; i < NUM_OUTPUTS; i++) {
        canvas.add(new Strip(START_PIN + i, STRAND_LEN));
    }
    int brightness = 16;
    canvas.setBrightness(brightness);
    canvas.setup();
    for (int i = 0; i < NUM_OUTPUTS; i++) {
        newDrip(drips[i]);
    }

    Mode mode = COLORS;
    int solo = 0;
    char line[8];
    int lineLen = 0;
    printHelp();
    printTable();
    announce(mode, solo, brightness);

    absolute_time_t next = get_absolute_time();
    while (true) {
        int c;
        while ((c = getchar_timeout_us(0)) >= 0) {
            bool changed = true;
            if (c >= '0' && c <= '9') {
                if (lineLen < (int)sizeof(line) - 1) {
                    line[lineLen++] = (char)c;
                }
                changed = false;
            } else if (c == '\r' || c == '\n') {
                line[lineLen] = 0;
                int k = atoi(line);
                if (lineLen == 0) {
                    changed = false;
                } else if (k >= 1 && k <= NUM_OUTPUTS) {
                    mode = SOLO;
                    solo = k;
                } else {
                    printf("Pick an output from 1 to %d\n", NUM_OUTPUTS);
                    changed = false;
                }
                lineLen = 0;
            } else if (c == 'c' || c == 'C') {
                mode = COLORS;
            } else if (c == 'n' || c == 'N') {
                mode = NUMBERS;
            } else if (c == 'd' || c == 'D') {
                mode = DRIPS;
            } else if (c == '+' || c == '=') {
                brightness = brightness >= 128 ? 255 : brightness * 2;
                canvas.setBrightness(brightness);
            } else if (c == '-') {
                brightness = brightness > 2 ? brightness / 2 : 1;
                canvas.setBrightness(brightness);
            } else if (c == 'p' || c == 'P') {
                printTable();
                changed = false;
            } else {
                printHelp();
                changed = false;
            }
            if (changed) {
                announce(mode, solo, brightness);
            }
        }

        canvas.clear();
        for (int i = 0; i < NUM_OUTPUTS; i++) {
            switch (mode) {
                case COLORS:
                    canvas.fillRow(i, kColors[i % 3]);
                    if (i % 8 == 0) {
                        for (int x = 0; x < 8 && x < STRAND_LEN; x++) {
                            canvas.set(x, i, RGB(255, 255, 255));
                        }
                    }
                    break;
                case NUMBERS:
                    for (int x = 0; x <= i && x < STRAND_LEN; x++) {
                        canvas.set(x, i, kColors[i % 3]);
                    }
                    break;
                case DRIPS: {
                    Drip& d = drips[i];
                    for (int t = 0; t < d.len; t++) {
                        int x = d.pos - t;
                        if (x >= 0 && x < STRAND_LEN) {
                            RGB px =
                                d.color.scale8((uint8_t)(255 - t * 255 / d.len));
                            canvas.set(x, i, px);
                        }
                    }
                    if (++d.wait >= d.speed) {
                        d.wait = 0;
                        if (++d.pos - d.len >= STRAND_LEN) {
                            newDrip(d);
                        }
                    }
                    break;
                }
                case SOLO:
                    if (i == solo - 1) {
                        canvas.fillRow(i, RGB(255, 255, 255));
                    }
                    break;
            }
        }
        canvas.show();
        next = delayed_by_us(next, 1000000 / FPS);
        sleep_until(next);
    }
}
