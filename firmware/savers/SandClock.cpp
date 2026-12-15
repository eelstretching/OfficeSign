#include "SandClock.h"

#include <string.h>

#include "pico/rand.h"
#include "pico/time.h"

namespace sign {

// Gravity, pixels per second squared: a grain falls the sign's 32 rows in
// 0.2 s. The whole change is over in about 0.85 s, before the next second.
static constexpr uint64_t kGravity = 1600;
static constexpr int kDrainSpreadMs = 200;   // Old grains let go over this long...
static constexpr int kDrainTiltMs = 100;     // ...higher ones a little later.
static constexpr int kPourStartMs = 250;     // New grains start dropping here,
static constexpr int kPourRowsMs = 300;      // the foot first, the top last,
static constexpr int kPourJitterMs = 100;    // a little at random.
static constexpr int kDoneMs = 900;

static const RGB kSand(255, 170, 40);  // Warm amber, like an egg timer.

static int randBelow(int n) { return n > 0 ? (int)(get_rand_32() % (uint32_t)n) : 0; }

// How far a grain has fallen `us` after letting go.
static int fallen(int64_t us) {
    if (us <= 0) return 0;
    uint64_t u = (uint64_t)us;
    return (int)(kGravity * u * u / 2000000000000ull);
}

SandClock::SandClock(Canvas* canvas, const DaliFace* face)
    : Animation(canvas, nullptr), face(face) {
    setName("Sand");
    maxGrains = face->advance() * face->height();
    for (Cell& c : cells) {
        c.out = new Grain[maxGrains];
        c.in = new Grain[maxGrains];
    }
    left = ((int)canvas->getWidth() - face->advance() * kCells) / 2;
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
            (uint16_t)(randBelow(kDrainSpreadMs) + cell.out[i].y * kDrainTiltMs / rows);
    }
    cell.nIn = grainsOf(c, cell.in);
    for (int i = 0; i < cell.nIn; i++) {
        cell.in[i].startMs = (uint16_t)(kPourStartMs + cell.in[i].y * kPourRowsMs / rows +
                                        randBelow(kPourJitterMs));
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
    for (int i = 0; i < kCells; i++) {
        cells[i].shown = buf[i];
        cells[i].moving = false;
    }
    canvas->clear();
}

bool SandClock::step() {
    uint64_t now = time_us_64();
    char buf[16];
    daliTimeString(buf, sizeof(buf));
    canvas->clear();
    for (int i = 0; i < kCells; i++) {
        Cell& c = cells[i];
        if (c.moving && now - c.changeUs >= kDoneMs * 1000ull) c.moving = false;
        if (buf[i] && buf[i] != c.shown) change(c, buf[i], now);
        drawCell(c, left + i * face->advance(), now, kSand);
    }
    return true;
}

}  // namespace sign
