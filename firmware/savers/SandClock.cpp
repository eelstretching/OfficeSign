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
// pours in over the next 2 s or so in five layers, 0.45 s apart.
SandClock::SandClock(Canvas* canvas, const DaliFace* face, bool slow)
    : Animation(canvas, nullptr),
      face(face),
      slow(slow),
      timing(slow ? Timing{400, 1500, 500, 1200, 1800, 80, 4300, 5}
                  : Timing{1600, 200, 100, 250, 300, 100, 900, 0}),
      numCells(slow ? 5 : 8) {
    setName(slow ? "Hourglass" : "Sand");
    maxGrains = face->advance() * face->height();
    for (Cell& c : cells) {
        c.out = new Grain[maxGrains];
        c.in = new Grain[maxGrains];
    }
    left = ((int)canvas->getWidth() - face->advance() * numCells) / 2;
    if (slow) {
        colon = new Grain[maxGrains];
        nColon = grainsOf(':', colon);
        // The two dots: split at the middle of the gap between them.
        int lo = 127, hi = -128;
        for (int i = 0; i < nColon; i++) {
            if (colon[i].y < lo) lo = colon[i].y;
            if (colon[i].y > hi) hi = colon[i].y;
        }
        colonSplit = (lo + hi + 1) / 2;
        int bottomTop = lo, topBottom = hi;
        for (int i = 0; i < nColon; i++) {
            if (colon[i].y < colonSplit && colon[i].y > bottomTop) bottomTop = colon[i].y;
            if (colon[i].y >= colonSplit && colon[i].y < topBottom) topBottom = colon[i].y;
        }
        colonDrop = topBottom - lo;  // Top dot's foot down to the bottom dot's foot.
        colonTopFoot = topBottom;
        colonBottomFoot = lo;
        // Lift the colon up to 4 rows (as far as the top dot allows), so the
        // bottom dot has room to drain and the grains are easier to see.
        int room = (int)canvas->getHeight() - 1 - (bottom + hi);
        colonLift = room < 4 ? room : 4;
    }
    bottom = ((int)canvas->getHeight() - face->height()) / 2;
}

SandClock::~SandClock() {
    delete[] colon;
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
        int delayMs;
        if (timing.pourBands > 1) {
            // Layers from the foot up: a layer's grains fall together, and
            // there's a beat between layers so you can see the digit build.
            int band = cell.in[i].y * timing.pourBands / rows;
            delayMs = band * timing.pourRowsMs / (timing.pourBands - 1);
        } else {
            delayMs = cell.in[i].y * timing.pourRowsMs / rows;
        }
        cell.in[i].startMs =
            (uint16_t)(timing.pourStartMs + delayMs + randBelow(timing.pourJitterMs));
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

// Every second: the bottom dot drains out of the sign grain by grain, the top
// dot falls into its place, and a new top dot piles in from above, grain by
// grain. A
// falling dot leaves a faint, sparse trail of grains behind it, longer the
// faster it goes.
void SandClock::drawColon(int x, uint64_t nowUs, const RGB& color) {
    const int height = (int)canvas->getHeight();
    const int width = (int)canvas->getWidth();
    const int base = bottom + colonLift;  // Raised, so there's more room to fall.
    int64_t t = (int64_t)(nowUs - secondStartUs);
    int topDot = fallen(t - 150000);
    if (topDot > colonDrop) topDot = colonDrop;
    uint32_t second = (uint32_t)(secondStartUs / 1000000);

    // Trail length for a dot falling for `us`: a pixel per 25 px/s, up to 5.
    auto trail = [&](int64_t us, bool landed) {
        if (us <= 0 || landed) return 0;
        int len = (int)(timing.gravity * (uint64_t)us / 1000000 / 25);
        return len > 5 ? 5 : len;
    };
    auto plot = [&](int px, int py, const RGB& c) {
        if (px >= 0 && px < width && py >= 0 && py < height) canvas->set(px, py, c);
    };

    // Two passes: trails first, so the dots draw over them.
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < nColon; i++) {
            const Grain& g = colon[i];
            int px = x + g.x;
            int ys[2], lens[2];
            int n = 0;
            // Grain-by-grain timing: a row at a time, 60 ms apart, each grain
            // a little early or late (different every second).
            uint32_t h = (uint32_t)(i * 2654435761u) ^ (second * 40503u);
            int64_t jitter = (int64_t)((h >> 9) % 30) * 1000;
            if (g.y < colonSplit) {
                // The bottom dot drains out grain by grain, its foot first.
                int64_t release = (g.y - colonBottomFoot) * 60000 + jitter;
                ys[n] = base + g.y - fallen(t - release);
                lens[n++] = trail(t - release, false);
            } else {
                // The top dot, moving down.
                ys[n] = base + g.y - topDot;
                lens[n++] = trail(t - 150000, topDot >= colonDrop);
                // Its replacement piles in grain by grain from above the
                // sign, its foot first.
                int row = g.y - colonTopFoot;
                int64_t release = 250000 + row * 60000 + jitter;
                int target = base + g.y;
                int y = height + row - fallen(t - release);
                ys[n] = y < target ? target : y;
                lens[n++] = trail(t - release, y <= target);
            }
            for (int k = 0; k < n; k++) {
                if (pass == 1) {
                    plot(px, ys[k], color);
                    continue;
                }
                for (int d = 1; d <= lens[k]; d++) {
                    // Sparse: about one grain in two, different every second.
                    uint32_t hash = (uint32_t)(px * 73856093) ^ (uint32_t)(d * 19349663) ^
                                    (second * 83492791u) ^ (uint32_t)(k * 2654435761u);
                    if ((hash >> 7) % 2 != 0) continue;
                    RGB dim = color;
                    static const uint8_t kFade[5] = {140, 90, 55, 35, 20};
                    dim.nscale8(kFade[d - 1]);
                    plot(px, ys[k] + d, dim);
                }
            }
        }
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
            c.shown = ':';
            c.moving = false;
            drawColon(x, now, kSand);
            continue;
        }
        if (c.moving && now - c.changeUs >= (uint64_t)timing.doneMs * 1000) c.moving = false;
        if (buf[i] && buf[i] != c.shown) change(c, buf[i], now);
        drawCell(c, x, now, kSand);
    }
    return true;
}

}  // namespace sign
