#pragma once

// How the office sign's panels are wired: shared by OfficeSign and SignTest.
// The sign is a PANELS_X x PANELS_Y grid of PANEL_WIDTH x PANEL_HEIGHT
// zig-zag panels, one output (pin) each.

#define PANEL_WIDTH 32
#define PANEL_HEIGHT 8
#define PANELS_X 4
#define PANELS_Y 4
#define NUM_PANELS (PANELS_X * PANELS_Y)

// Output k (from 1) is GP START_PIN + k - 1: GP0 up on the LED processor
// board, GP2 up on a Pico 2 W (off UART0).
#ifdef LED_PROCESSOR_BOARD
#define START_PIN 0
#else
#define START_PIN 2
#endif

// Which output drives the panel at each place on the sign, seen from the
// front, bottom row first ([y][x], y = 0 at the bottom). Columns go up from
// the bottom left: the left two columns are on the first output board
// (outputs 1-8), the right two on the second (9-16).
//
//    4  8 | 12 16      top
//    3  7 | 11 15
//    2  6 | 10 14
//    1  5 |  9 13      bottom
static const int kPanelOutput[PANELS_Y][PANELS_X] = {
    {1, 5, 9, 13},
    {2, 6, 10, 14},
    {3, 7, 11, 15},
    {4, 8, 12, 16},
};
