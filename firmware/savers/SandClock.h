#pragma once
//
// Sand clock: when a digit changes, the old one drains out of the bottom of
// the sign a pixel at a time, at random, and the new one pours in from the
// top, pixel by pixel, each grain falling under gravity and stacking up from
// the foot of the digit, in the same digits as the Dali clock (DaliFace).
// Fast: HH:MM:SS across the whole sign, each change over in 0.85 s. Slow (an
// hourglass): HH:MM, a leisurely 4 s pour in layers once a minute, and every second
// the colon's bottom dot drops out, the top dot falls into its place and a
// new top dot falls in from above.

#include <stdint.h>

#include "Animation.h"
#include "DaliClock.h"

namespace sign {

class SandClock : public Animation {
   public:
    SandClock(Canvas* canvas, const DaliFace* face, bool slow = false);
    ~SandClock() override;
    SandClock(const SandClock&) = delete;
    SandClock& operator=(const SandClock&) = delete;

    int getFPS() override { return 0; }  // Goes by the clock.
    void init() override;
    bool step() override;

    static constexpr int kCells = 8;  // "HH:MM:SS" (slow: "HH:MM", 5)

   private:
    struct Grain {
        int8_t x, y;       // Where it sits in the digit (cell coordinates, y up).
        uint16_t startMs;  // When it lets go (old digit) or is dropped (new digit).
    };
    struct Cell {
        char shown = 0;      // The character it's showing or pouring in.
        uint64_t changeUs = 0;
        bool moving = false;
        int nOut = 0, nIn = 0;
        Grain* out = nullptr;  // The old digit's grains, draining away.
        Grain* in = nullptr;   // The new digit's grains, pouring in.
    };

    struct Timing {
        uint64_t gravity;  // Pixels per second squared.
        int drainSpreadMs, drainTiltMs, pourStartMs, pourRowsMs, pourJitterMs, doneMs;
        int pourBands;  // 0: row by row; else the digit pours in this many layers.
    };
    const DaliFace* face;
    const bool slow;
    const Timing timing;
    const int numCells;
    Cell cells[kCells];
    char lastTime[16] = {};
    uint64_t secondStartUs = 0;  // When the clock last ticked (for the colon).
    Grain* colon = nullptr;      // The colon's grains (hourglass only),
    int nColon = 0;
    int colonSplit = 0;          // below this row: the bottom dot,
    int colonDrop = 0;           // how far the top dot falls to replace it,
    int colonTopFoot = 0;        // the top dot's lowest row,
    int colonBottomFoot = 0;     // and the bottom dot's.
    int colonLift = 0;           // Rows the colon is raised above the digits' line.
    int maxGrains = 0;
    int left = 0, bottom = 0;

    int grainsOf(char c, Grain* g) const;
    void change(Cell& cell, char c, uint64_t nowUs);
    void drawCell(const Cell& cell, int x, uint64_t nowUs, const RGB& color);
    int fallen(int64_t us) const;
    void drawColon(int x, uint64_t nowUs, const RGB& color);
};

}  // namespace sign
