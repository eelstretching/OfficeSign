// Desktop check for the sand clock: runs a simulated minute at 40 fps and
// checks every second's digits have fully landed (matching a still Dali
// frame) before the next second, with nothing drawn off the sign. With an
// argument, prints frames for a preview instead.
//   g++ -std=c++17 -O2 -I. -I.. -I../../../PicoLEDs/include sand_test.cpp ../SandClock.cpp ../DaliClock.cpp -o sand_test && ./sand_test
#include <stdlib.h>
#include <string.h>
#include "SandClock.h"
#include "spleen_16x32_font.h"

uint64_t gFakeUs = 0;

int main(int argc, char**) {
    srandom(1);
    sign::DaliFace face(font_spleen_16x32, 28, true);
    Canvas c, ref;
    sign::SandClock sand(&c, &face);
    gFakeUs = 7000000;
    sand.start(gFakeUs);
    sand.init();
    int bad = 0, checked = 0;
    for (int f = 0; f < 40 * 60; f++) {
        gFakeUs += 25000;
        sand.tick(gFakeUs);
        sand.step();
        if (argc > 1) {
            if (f < 40 * 6) {
                for (int y = 31; y >= 0; y--) {
                    for (int x = 0; x < 128; x++) {
                        RGB p = c.px[y][x];
                        putchar(p.r | p.g | p.b ? '#' : '.');
                    }
                    putchar('\n');
                }
                putchar('\n');
            }
            continue;
        }
        // 950 ms into each second: all landed, so the frame matches a still
        // drawing of the time.
        if (gFakeUs % 1000000 == 950000) {
            char buf[16];
            sign::daliTimeString(buf, sizeof buf);
            sign::DaliText still;
            still.show(buf, 0);
            ref.clear();
            still.draw(&ref, face, 0, 2, RGB(255, 170, 40), 0);
            bad += memcmp(c.px, ref.px, sizeof c.px) != 0;
            checked++;
        }
    }
    if (argc > 1) return 0;
    printf("%d seconds checked, %d not settled\n%s\n", checked, bad, bad ? "FAIL" : "PASS");
    return bad != 0;
}
