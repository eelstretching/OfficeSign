#include "DaliClock.h"

#include <stdio.h>
#include <string.h>

#include "pico/aon_timer.h"
#include "pico/time.h"

namespace sign {

static const DaliFace::Row kEmptyRow = {0, {0}, {0}};

int DaliFace::glyphOf(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c == ':') return 10;
    return -1;
}

const DaliFace::Row& DaliFace::row(int g, int r) const {
    if (g < 0 || g >= kGlyphs || r < 0 || r >= h) return kEmptyRow;
    return table[g * h + r];
}

DaliFace::DaliFace(const bdf_font_t& font, int inkRows, bool bold) {
    const int* meta = font.meta;
    const int first = meta[FONT_META_FIRST_CHAR];
    const int last = meta[FONT_META_LAST_CHAR];
    // Every glyph is placed in the font's own box: frame row 0 is its top,
    // frameH rows down to its bottom.
    const int frameH = meta[FONT_META_BBX_HEIGHT];
    const int frameTop = meta[FONT_META_BBX_HEIGHT] + meta[FONT_META_BBX_YOFF] - 1;
    adv = meta[FONT_META_BBX_WIDTH];
    if (frameH <= 0 || frameH > 64) return;

    // Each glyph's rows of bits, laid out in the frame (64 bits a row).
    uint64_t* bits = new uint64_t[kGlyphs * frameH]();
    int inkTop = frameH, inkBottom = -1;
    // Zero is drawn from the letter O: Spleen's zero has a slash through it,
    // which melts into a mess and isn't the classic clock look.
    static const char kChars[kGlyphs + 1] = "O123456789:";
    for (int g = 0; g < kGlyphs; g++) {
        int c = kChars[g];
        if (g == 0 && (c < first || c > last || font.index[c - first] < 0)) c = '0';
        if (c < first || c > last) continue;
        int off = font.index[c - first];
        if (off < 0) continue;
        const int* rec = font.data + off;
        int w = rec[1], gh = rec[2], xoff = rec[3], yoff = rec[4];
        if (g == 1) adv = rec[5];
        int bytes = (w + 7) / 8;
        int top = gh + yoff - 1;  // Glyph row 0, in rows above the baseline.
        for (int r = 0; r < gh; r++) {
            int fr = frameTop - (top - r);
            if (fr < 0 || fr >= frameH) continue;
            uint32_t rowBits = (uint32_t)rec[7 + r];
            for (int col = 0; col < w; col++) {
                if ((rowBits >> (bytes * 8 - 1 - col)) & 1) {
                    int x = xoff + col;
                    if (x >= 0 && x < 64) bits[g * frameH + fr] |= 1ull << x;
                }
            }
            if (g < 10 && bits[g * frameH + fr]) {
                if (fr < inkTop) inkTop = fr;
                if (fr > inkBottom) inkBottom = fr;
            }
        }
    }
    if (inkBottom < inkTop) {
        delete[] bits;
        return;
    }

    // The digits' ink rows, top to foot, resampled to the height asked for.
    int span = inkBottom - inkTop + 1;
    h = inkRows > 0 ? inkRows : span;
    table = new Row[kGlyphs * h];
    for (int g = 0; g < kGlyphs; g++) {
        for (int r = 0; r < h; r++) {
            uint64_t b = bits[g * frameH + inkTop + r * span / h];
            if (bold) b |= b << 1;  // One pixel heavier, to the right.
            Row& out = table[g * h + r];
            out.n = 0;
            for (int x = 0; x < 64 && b >> x;) {
                if (!((b >> x) & 1)) {
                    x++;
                    continue;
                }
                int start = x;
                while (x < 64 && ((b >> x) & 1)) x++;
                if (out.n < kMaxRuns) {
                    out.x0[out.n] = (int8_t)start;
                    out.x1[out.n] = (int8_t)x;
                    out.n++;
                } else {
                    out.x1[kMaxRuns - 1] = (int8_t)x;  // Too many: widen the last.
                }
            }
        }
    }
    delete[] bits;
}

DaliFace::~DaliFace() { delete[] table; }

// Run i of `k` slots, spreading a row's `n` runs evenly over them (a run is
// repeated when the other digit has more). An empty row becomes a point in
// the middle of the matching run of the other row, so ink grows out of it.
static void slot(const DaliFace::Row& row, const DaliFace::Row& other, int i, int k, int& x0,
                 int& x1) {
    if (row.n > 0) {
        int j = i * row.n / k;
        x0 = row.x0[j];
        x1 = row.x1[j];
    } else {
        int j = i * other.n / k;
        x0 = x1 = (other.x0[j] + other.x1[j]) / 2;
    }
}

void DaliText::show(const char* text, uint64_t nowUs) {
    if (started && strncmp(text, to, kMaxChars) == 0) return;
    // A new change mid-melt starts from where it was going.
    snprintf(from, sizeof(from), "%.*s", kMaxChars, started ? to : text);
    snprintf(to, sizeof(to), "%.*s", kMaxChars, text);
    startUs = nowUs;
    started = true;
}

void DaliText::draw(Canvas* canvas, const DaliFace& face, int x, int bottom, const RGB& color,
                    uint64_t nowUs) const {
    // Progress 0-256 with ease in and out (smoothstep), so digits start and
    // land gently.
    uint64_t elapsed = nowUs - startUs;
    int p = elapsed >= meltUs ? 256 : (int)(elapsed * 256 / meltUs);
    int t = p * p * (768 - 2 * p) / 65536;

    const int width = (int)canvas->getWidth();
    const int height = (int)canvas->getHeight();
    const int rows = face.height();
    for (int i = 0; to[i] && i < kMaxChars; i++, x += face.advance()) {
        int a = DaliFace::glyphOf(from[i] ? from[i] : ' ');
        int b = DaliFace::glyphOf(to[i]);
        int tt = a == b ? 256 : t;  // Unchanged characters are drawn as they are.
        for (int r = 0; r < rows; r++) {
            int y = bottom + rows - 1 - r;
            if (y < 0 || y >= height) continue;
            const DaliFace::Row& ra = face.row(a, r);
            const DaliFace::Row& rb = face.row(b, r);
            int k = ra.n > rb.n ? ra.n : rb.n;
            for (int s = 0; s < k; s++) {
                int a0, a1, b0, b1;
                slot(ra, rb, s, k, a0, a1);
                slot(rb, ra, s, k, b0, b1);
                int x0 = x + (a0 * 256 + (b0 - a0) * tt + 128) / 256;
                int x1 = x + (a1 * 256 + (b1 - a1) * tt + 128) / 256;
                if (x0 < 0) x0 = 0;
                if (x1 > width) x1 = width;
                for (int px = x0; px < x1; px++) canvas->set(px, y, color);
            }
        }
    }
}

void daliTimeString(char* buf, int len) {
    struct tm tm = {};
    aon_timer_get_time_calendar(&tm);
    snprintf(buf, (size_t)len, "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
}

DaliClock::DaliClock(Canvas* canvas, const DaliFace* face)
    : Animation(canvas, nullptr), face(face) {
    setName("Dali");
}

void DaliClock::init() {
    char buf[16];
    daliTimeString(buf, sizeof(buf));
    nowUs = time_us_64();
    text.show(buf, nowUs);
}

bool DaliClock::step() {
    nowUs = time_us_64();
    char buf[16];
    daliTimeString(buf, sizeof(buf));
    text.show(buf, nowUs);

    // One trip round the colour wheel every 4 minutes: calm, but alive.
    RGB color;
    color.setHue((uint8_t)(nowUs / (240000000ull / 256)));

    canvas->clear();
    int w = face->advance() * 8;
    int x = ((int)canvas->getWidth() - w) / 2;
    int bottom = ((int)canvas->getHeight() - face->height()) / 2;
    text.draw(canvas, *face, x, bottom, color, nowUs);
    return true;
}

}  // namespace sign
