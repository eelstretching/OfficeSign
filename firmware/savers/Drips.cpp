#include "Drips.h"

#include "pico/rand.h"

namespace sign {

// Christmas-y colors (Steve's taste: calm, warm, no rainbow soup).
static const RGB kColors[] = {RGB(255, 0, 0),   RGB(0, 200, 0),   RGB(255, 255, 255),
                              RGB(255, 150, 20), RGB(40, 80, 255), RGB(160, 0, 255)};
static constexpr int kNumColors = sizeof(kColors) / sizeof(kColors[0]);

static int randRange(int lo, int hi) { return lo + (int)(get_rand_32() % (uint32_t)(hi - lo + 1)); }

Drips::Drips(Canvas* canvas) : Animation(canvas, nullptr) {
    setName("Drips");
    columns = (int)canvas->getWidth();
    rows = (int)canvas->getHeight();
    drops = new Drop[columns];
}

Drips::~Drips() { delete[] drops; }

void Drips::newDrop(Drop& d, bool anywhere) {
    d.len = (int16_t)randRange(3, 12);
    d.speed = (int16_t)randRange(4, 20);
    d.color = kColors[get_rand_32() % kNumColors];
    // Start above the top, a random way up, so they don't arrive together.
    // At init, anywhere on the sign, so it doesn't start empty.
    int start = anywhere ? randRange(-rows, rows) : -randRange(1, rows * 2);
    d.headMilli = start * 1000;
}

void Drips::init() {
    for (int x = 0; x < columns; x++) {
        newDrop(drops[x], true);
    }
    canvas->clear();
}

bool Drips::step() {
    canvas->clear();
    uint32_t us = getFrameUs();
    for (int x = 0; x < columns; x++) {
        Drop& d = drops[x];
        d.headMilli += (int32_t)((uint64_t)d.speed * us / 1000);
        int head = d.headMilli / 1000;
        for (int t = 0; t < d.len; t++) {
            int down = head - t;  // Pixels down from the top.
            if (down < 0 || down >= rows) {
                continue;
            }
            RGB px = d.color;
            px.nscale8((uint8_t)(255 - t * 255 / d.len));
            canvas->set(x, rows - 1 - down, px);
        }
        if (head - d.len >= rows) {
            newDrop(d, false);
        }
    }
    return true;
}

}  // namespace sign
