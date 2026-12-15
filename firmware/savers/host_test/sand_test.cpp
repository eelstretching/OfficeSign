// Desktop check for the sand clock: runs a simulated minute at 40 fps and
// checks every second's digits have fully landed (matching a still Dali
// frame) before the next second, with nothing drawn off the sign. With an
// argument "slow", checks the HH:MM hourglass the same way 4.9 s into each
// minute; "frames" or "slowframes" prints frames for a preview instead.
//   g++ -std=c++17 -O2 -I. -I.. -I../../../PicoLEDs/include sand_test.cpp ../SandClock.cpp ../DaliClock.cpp -o sand_test && ./sand_test
#include <stdlib.h>
#include <string.h>
#include "SandClock.h"
#include "spleen_16x32_font.h"

uint64_t gFakeUs = 0;

int main(int argc, char** argv) {
    srandom(1);
    sign::DaliFace face(font_spleen_16x32, 28, true);
    Canvas c, ref;
    bool slow = argc > 1 && argv[1][0] == 's';  // "slow" or "slowframes"
    bool frames = argc > 1 && strstr(argv[1], "frames");
    sign::SandClock sand(&c, &face, slow);
    gFakeUs = 7000000;
    sand.start(gFakeUs);
    sand.init();
    int bad = 0, checked = 0;
    for (int f = 0; f < 40 * (slow ? 180 : 60); f++) {
        gFakeUs += 25000;
        sand.tick(gFakeUs);
        sand.step();
        if (frames) {
            if (slow ? (f >= 40 * 62 && f < 40 * 68) : f < 40 * 6) {
                for (int y = 31; y >= 0; y--) {
                    for (int x = 0; x < 128; x++) {
                        RGB p = c.px[y][x];
                        putchar(!(p.r | p.g | p.b) ? '.' : p.r > 200 ? '#' : '+');
                    }
                    putchar('\n');
                }
                putchar('\n');
            }
            continue;
        }
        // 950 ms into each second: all landed, so the frame matches a still
        // drawing of the time.
        // Slow: checked 4.9 s into each minute (pour and colon settled).
        bool due = !slow && gFakeUs % 1000000 == 950000;
        char buf[16];
        sign::daliTimeString(buf, sizeof buf);
        if (slow && buf[6] == '0' && buf[7] == '4' && gFakeUs % 1000000 == 900000) {
            buf[5] = 0;
            due = true;
        }
        if (due) {
            sign::DaliText still;
            still.show(buf, 0);
            ref.clear();
            still.draw(&ref, face, slow ? 24 : 0, 2, RGB(255, 170, 40), 0);
            if (slow) {
                // The hourglass lifts its colon: compare the digits only.
                for (int y = 0; y < 32; y++) {
                    for (int x = 24 + 32; x < 24 + 48; x++) c.px[y][x] = ref.px[y][x] = RGB();
                }
            }
            bad += memcmp(c.px, ref.px, sizeof c.px) != 0;
            checked++;
        }
    }
    if (frames) return 0;
    printf("%d seconds checked, %d not settled\n%s\n", checked, bad, bad ? "FAIL" : "PASS");
    return bad != 0;
}
