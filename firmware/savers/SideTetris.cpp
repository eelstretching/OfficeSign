#include "SideTetris.h"

#include <stdlib.h>
#include <string.h>

#include "pico/rand.h"

namespace sign {

// The seven pieces, as (across, down) cells in their first rotation.
static const int8_t kBase[7][4][2] = {
    {{0, 1}, {1, 1}, {2, 1}, {3, 1}},  // I
    {{1, 0}, {2, 0}, {1, 1}, {2, 1}},  // O
    {{0, 1}, {1, 1}, {2, 1}, {1, 0}},  // T
    {{1, 0}, {2, 0}, {0, 1}, {1, 1}},  // S
    {{0, 0}, {1, 0}, {1, 1}, {2, 1}},  // Z
    {{0, 0}, {0, 1}, {1, 1}, {2, 1}},  // J
    {{2, 0}, {0, 1}, {1, 1}, {2, 1}},  // L
};

static const RGB kColors[7] = {
    RGB(0, 200, 255),  // I
    RGB(255, 210, 0),  // O
    RGB(170, 0, 255),  // T
    RGB(0, 230, 0),    // S
    RGB(255, 0, 0),    // Z
    RGB(0, 60, 255),   // J
    RGB(255, 120, 0),  // L
};

// How long between the AI's slides and turns.
static constexpr uint64_t kMoveUs = 40000;

const SideTetris::Cell* SideTetris::shape(int type, int rot) {
    static Cell rots[7][4][4];
    static bool made = false;
    if (!made) {
        for (int t = 0; t < 7; t++) {
            for (int i = 0; i < 4; i++) {
                rots[t][0][i] = {kBase[t][i][0], kBase[t][i][1]};
            }
            for (int r = 1; r < 4; r++) {
                // Turn the last rotation a quarter, then move it back into its
                // box (smallest across and down both 0, except I/O keep their
                // place well enough this way).
                int minC = 99, minD = 99;
                Cell tmp[4];
                for (int i = 0; i < 4; i++) {
                    const Cell& p = rots[t][r - 1][i];
                    tmp[i] = {(int8_t)p.d, (int8_t)(3 - p.c)};
                    if (tmp[i].c < minC) minC = tmp[i].c;
                    if (tmp[i].d < minD) minD = tmp[i].d;
                }
                for (int i = 0; i < 4; i++) {
                    rots[t][r][i] = {(int8_t)(tmp[i].c - minC), (int8_t)(tmp[i].d - minD)};
                }
            }
        }
        made = true;
    }
    return rots[type][rot & 3];
}

SideTetris::SideTetris(Canvas* canvas) : Animation(canvas, nullptr) { setName("Tetris"); }

void SideTetris::init() {
    memset(board, 0, sizeof board);
    over = false;
    clearing = false;
    bag = 0;
    lastFallUs = nowUs;
    spawn();
}

bool SideTetris::fits(int t, int r, int c, int d) const {
    const Cell* s = shape(t, r);
    for (int i = 0; i < 4; i++) {
        int cc = c + s[i].c, dd = d + s[i].d;
        if (cc < 0 || cc >= kCols || dd >= kDepth) {
            return false;
        }
        if (dd >= 0 && board[dd][cc]) {
            return false;
        }
    }
    return true;
}

void SideTetris::place(uint8_t b[kDepth][kCols], int t, int r, int c, int d) const {
    const Cell* s = shape(t, r);
    for (int i = 0; i < 4; i++) {
        int dd = d + s[i].d;
        if (dd >= 0) {
            b[dd][c + s[i].c] = (uint8_t)(t + 1);
        }
    }
}

/// @brief Scores a board (higher is better) with Yiyuan Lee's four-feature
/// weights (2013, genetic-algorithm tuned; the El-Tetris family), with its
/// full lines already counted and taken out. Weights times 1000.
int SideTetris::score(uint8_t b[kDepth][kCols]) const {
    // Count and remove full lines.
    int lines = 0;
    for (int d = kDepth - 1; d >= 0; d--) {
        bool isFull = true;
        for (int c = 0; c < kCols && isFull; c++) {
            isFull = b[d][c] != 0;
        }
        if (isFull) {
            lines++;
            memmove(b[1], b[0], (size_t)d * kCols);
            memset(b[0], 0, kCols);
            d++;  // Look at this depth again.
        }
    }
    int heights[kCols];
    int holes = 0;
    for (int c = 0; c < kCols; c++) {
        heights[c] = 0;
        bool seen = false;
        for (int d = 0; d < kDepth; d++) {
            if (b[d][c]) {
                if (!seen) {
                    heights[c] = kDepth - d;
                    seen = true;
                }
            } else if (seen) {
                holes++;
            }
        }
    }
    int agg = 0, bump = 0;
    for (int c = 0; c < kCols; c++) {
        agg += heights[c];
        if (c > 0) {
            bump += abs(heights[c] - heights[c - 1]);
        }
    }
    return -510 * agg + 761 * lines - 357 * holes - 184 * bump;
}

void SideTetris::plan() {
    static uint8_t trial[kDepth][kCols];
    int best = -0x7fffffff;
    targetRot = rot;
    targetC = pc;
    for (int r = 0; r < 4; r++) {
        for (int c = -3; c < kCols; c++) {
            if (!fits(type, r, c, pd)) {
                continue;
            }
            int d = pd;
            while (fits(type, r, c, d + 1)) {
                d++;
            }
            memcpy(trial, board, sizeof board);
            place(trial, type, r, c, d);
            int s = score(trial);
            if (s > best) {
                best = s;
                targetRot = r;
                targetC = c;
            }
        }
    }
}

void SideTetris::spawn() {
    if (bag == 0) {
        bag = 0x7f;  // A fresh bag of all seven, so no long droughts.
    }
    int pick;
    do {
        pick = (int)(get_rand_32() % 7);
    } while (!(bag & (1u << pick)));
    bag &= ~(1u << pick);
    type = pick;
    rot = 0;
    pc = 3;
    pd = 0;
    dropping = false;
    if (!fits(type, rot, pc, pd)) {
        over = true;
        overAtUs = nowUs;
        return;
    }
    plan();
}

void SideTetris::lock() {
    place(board, type, rot, pc, pd);
    bool any = false;
    for (int d = 0; d < kDepth; d++) {
        full[d] = true;
        for (int c = 0; c < kCols && full[d]; c++) {
            full[d] = board[d][c] != 0;
        }
        any |= full[d];
    }
    if (any) {
        clearing = true;
        clearAtUs = nowUs;
    } else {
        spawn();
    }
}

void SideTetris::removeFullLines() {
    for (int d = 0; d < kDepth; d++) {
        if (full[d]) {
            memmove(board[1], board[0], (size_t)d * kCols);
            memset(board[0], 0, kCols);
            full[d] = false;
        }
    }
}

void SideTetris::input(Key key) {
    playerUntilUs = nowUs + kPlayerHoldUs;
    if (over || clearing) {
        return;
    }
    switch (key) {
        case Key::Up:
            if (fits(type, rot, pc + 1, pd)) pc++;
            break;
        case Key::Down:
            if (fits(type, rot, pc - 1, pd)) pc--;
            break;
        case Key::Rotate:
            if (fits(type, rot + 1, pc, pd)) rot = (rot + 1) & 3;
            break;
        case Key::Drop:
            dropping = true;
            break;
    }
}

void SideTetris::draw(uint64_t now) {
    canvas->clear();
    // Fade out at game over.
    uint8_t fade = 255;
    if (over) {
        uint64_t t = now - overAtUs;
        fade = t >= kOverUs ? 0 : (uint8_t)(255 - 255 * t / kOverUs);
    }
    auto cell = [&](int c, int d, RGB col) {
        col.nscale8(fade);
        int x = d * kCell, y = 1 + c * kCell;
        canvas->fillRect(x, y, x + kCell - 1, y + kCell - 1, col);
    };
    bool flashOn = clearing && ((now - clearAtUs) / 90000) % 2 == 0;
    for (int d = 0; d < kDepth; d++) {
        for (int c = 0; c < kCols; c++) {
            if (!board[d][c]) {
                continue;
            }
            cell(c, d, clearing && full[d] && flashOn ? RGB(255, 255, 255) : kColors[board[d][c] - 1]);
        }
    }
    if (!over && !clearing) {
        const Cell* s = shape(type, rot);
        for (int i = 0; i < 4; i++) {
            if (pd + s[i].d >= 0) {
                cell(pc + s[i].c, pd + s[i].d, kColors[type]);
            }
        }
    }
    // The floor, at the right edge.
    RGB floor(30, 30, 30);
    floor.nscale8(fade);
    int fx = kDepth * kCell;
    canvas->fillRect(fx, 0, canvas->getWidth() - 1, canvas->getHeight() - 1, floor);
}

bool SideTetris::step() {
    uint64_t now = nowUs;
    if (over) {
        if (now - overAtUs > kOverUs + 500000) {
            init();
        }
        draw(now);
        return true;
    }
    if (clearing) {
        if (now - clearAtUs >= kClearUs) {
            clearing = false;
            removeFullLines();
            spawn();
            lastFallUs = now;
        }
        draw(now);
        return true;
    }
    // The AI slides and turns the piece toward its plan as it falls.
    if (now >= playerUntilUs && now - lastMoveUs >= kMoveUs) {
        lastMoveUs = now;
        if (rot != targetRot && fits(type, rot + 1, pc, pd)) {
            rot = (rot + 1) & 3;
        } else if (pc < targetC && fits(type, rot, pc + 1, pd)) {
            pc++;
        } else if (pc > targetC && fits(type, rot, pc - 1, pd)) {
            pc--;
        }
    }
    uint64_t fallUs = dropping ? kFallUs / 8 : kFallUs;
    while (now - lastFallUs >= fallUs) {
        lastFallUs += fallUs;
        if (fits(type, rot, pc, pd + 1)) {
            pd++;
        } else {
            lock();
            lastFallUs = now;
            break;
        }
    }
    draw(now);
    return true;
}

}  // namespace sign
