#include "SandClock.h"

#include <string.h>

#include "pico/rand.h"
#include "pico/time.h"

namespace sign {

static const RGB kSand(255, 170, 40);  // Warm amber, like an egg timer.

static int randBelow(int n) { return n > 0 ? (int)(get_rand_32() % (uint32_t)n) : 0; }

// How far a grain has fallen `us` after letting go.
int SandClock::fallen(int64_t us) const {
    if (us <= 0) return 0;
    uint64_t u = (uint64_t)us;
    return (int)(timing.gravity * u * u / 2000000000000ull);
}

// Fast: a grain falls the sign's 32 rows in 0.2 s and a change is over in
// about 0.85 s, before the next second. Slow: grains fall at a quarter of
// that acceleration (32 rows in 0.4 s), let go over 1.5 s, and the new digit
// pours in over the next 2 s or so.
SandClock::SandClock(Canvas* canvas, const DaliFace* face, bool slow)
    : Animation(canvas, nullptr),
      face(face),
      slow(slow),
      timing(slow ? Timing{400, 1500, 500, 1200, 1800, 400, 4300}
                  : Timing{1600, 200, 100, 250, 300, 100, 900}),
      numCells(slow ? 5 : 8) {
    setName(slow ? "Hourglass" : "Sand");
    maxGrains = face->advance() * face->height();
    for (Cell& c : cells) {
        c.out = new Grain[maxGrains];
        c.in = new Grain[maxGrains];
    }
    left = ((int)canvas->getWidth() - face->advance() * numCells) / 2;
    bottom = ((int)canvas->getHeight() - face->height()) / 2;
}

SandClock::~SandClock() {
    for (Cell& c : cells) {
        delete[] c.out;
        delete[] c.in;
    }
}

int SandClock::grainsOf(char ch, Grain* g) const {
    int n = 0, g8 = DaliFace::glyphOf(ch), rows = face->height();
    for (int r = 0; r < rows; r++) {
        const DaliFace::Row& row = face->row(g8, r);
        for (int k = 0; k < row.n; k++) {
            for (int x = row.x0[k]; x < row.x1[k] && n < maxGrains; x++) {
                g[n].x = (int8_t)x;
                g[n].y = (int8_t)(rows - 1 - r);
                g[n].startMs = 0;
                n++;
            }
        }
    }
    return n;
}

void SandClock::change(Cell& cell, char c, uint64_t nowUs) {
    int rows = face->height();
    // Whatever it was showing (or pouring in) drains away.
    cell.nOut = grainsOf(cell.shown, cell.out);
    for (int i = 0; i < cell.nOut; i++) {
        cell.out[i].startMs =
            (uint16_t)(randBelow(timing.drainSpreadMs) + cell.out[i].y * timing.drainTiltMs / rows);
    }
    cell.nIn = grainsOf(c, cell.in);
    for (int i = 0; i < cell.nIn; i++) {
        cell.in[i].startMs = (uint16_t)(timing.pourStartMs + cell.in[i].y * timing.pourRowsMs / rows +
                                        randBelow(timing.pourJitterMs));
    }
    cell.shown = c;
    cell.changeUs = nowUs;
    cell.moving = true;
}

void SandClock::drawCell(const Cell& cell, int x, uint64_t nowUs, const RGB& color) {
    const int height = (int)canvas->getHeight();
    const int width = (int)canvas->getWidth();
    auto plot = [&](int px, int py) {
        if (px >= 0 && px < width && py >= 0 && py < height) canvas->set(px, py, color);
    };
    int64_t since = (int64_t)(nowUs - cell.changeUs);
    if (!cell.moving) {
        int rows = face->height(), g = DaliFace::glyphOf(cell.shown);
        for (int r = 0; r < rows; r++) {
            const DaliFace::Row& row = face->row(g, r);
            for (int k = 0; k < row.n; k++) {
                for (int px = row.x0[k]; px < row.x1[k]; px++) plot(x + px, bottom + rows - 1 - r);
            }
        }
        return;
    }
    for (int i = 0; i < cell.nOut; i++) {
        const Grain& g = cell.out[i];
        plot(x + g.x, bottom + g.y - fallen(since - g.startMs * 1000ll));
    }
    for (int i = 0; i < cell.nIn; i++) {
        const Grain& g = cell.in[i];
        int64_t t = since - g.startMs * 1000ll;
        if (t < 0) continue;  // Not dropped yet.
        int y = height - fallen(t);
        if (y < bottom + g.y) y = bottom + g.y;  // Landed.
        plot(x + g.x, y);
    }
}

void SandClock::init() {
    char buf[16];
    daliTimeString(buf, sizeof(buf));
    for (int i = 0; i < numCells; i++) {
        cells[i].shown = buf[i];
        cells[i].moving = false;
    }
    memcpy(lastTime, buf, sizeof(lastTime));
    secondStartUs = time_us_64();
    canvas->clear();
}

bool SandClock::step() {
    uint64_t now = time_us_64();
    char buf[16];
    daliTimeString(buf, sizeof(buf));
    if (strcmp(buf, lastTime) != 0) {
        memcpy(lastTime, buf, sizeof(lastTime));
        secondStartUs = now;
    }
    canvas->clear();
    for (int i = 0; i < numCells; i++) {
        Cell& c = cells[i];
        int x = left + i * face->advance();
        if (slow && buf[i] == ':') {
            // The hourglass's colon blinks: on for the first half of each second.
            c.shown = ':';
            c.moving = false;
            if (now - secondStartUs < 500000) drawCell(c, x, now, kSand);
            continue;
        }
        if (c.moving && now - c.changeUs >= (uint64_t)timing.doneMs * 1000) c.moving = false;
        if (buf[i] && buf[i] != c.shown) change(c, buf[i], now);
        drawCell(c, x, now, kSand);
    }
    return true;
}

}  // namespace sign
