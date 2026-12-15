// Desktop check for the Dali clock: every digit melts into every other one,
// starting exactly on the old digit and landing exactly on the new one,
// without drawing off the sign. With an argument, prints frames for a preview
// instead (one 128x32 frame of '.'/'#' per block).
//   g++ -std=c++17 -O2 -I. -I.. -I../../../PicoLEDs/include dali_test.cpp ../DaliClock.cpp -o dali_test && ./dali_test
#include <stdlib.h>
#include <string.h>
#include "DaliClock.h"
#include "spleen_16x32_font.h"
#include "spleen_8x16_font.h"

uint64_t gFakeUs = 0;

static void frame(Canvas& c, sign::DaliText& t, const sign::DaliFace& f, int x, int bottom,
                  uint64_t us) {
    c.clear();
    t.draw(&c, f, x, bottom, RGB(255, 255, 255), us);
}

static int check(const sign::DaliFace& f, const char* name) {
    Canvas c, ref;
    int bad = 0;
    for (int a = 0; a < 11; a++) {
        for (int b = 0; b < 11; b++) {
            char sa[2] = {"0123456789:"[a], 0}, sb[2] = {"0123456789:"[b], 0};
            sign::DaliText still, melt;
            still.show(sa, 0);
            frame(ref, still, f, 10, 2, 0);
            melt.show(sa, 0);
            melt.show(sb, 1000);
            frame(c, melt, f, 10, 2, 1000);  // Start: the old digit.
            bad += memcmp(c.px, ref.px, sizeof c.px) != 0;
            still = sign::DaliText();
            still.show(sb, 0);
            frame(ref, still, f, 10, 2, 0);
            frame(c, melt, f, 10, 2, 1000 + 600000);  // End: the new one.
            bad += memcmp(c.px, ref.px, sizeof c.px) != 0;
        }
    }
    printf("%s: %d x %d, %d mismatches\n", name, f.advance(), f.height(), bad);
    return bad;
}

int main(int argc, char** argv) {
    sign::DaliFace big(font_spleen_16x32), tall(font_spleen_16x32, 28), bold(font_spleen_16x32, 28, true), small(font_spleen_8x16);
    if (argc > 1) {
        // Preview: 19:14:57 -> 19:15:03 on the tall face at 40 fps.
        const sign::DaliFace& f = strcmp(argv[1], "native") == 0 ? big : strcmp(argv[1], "bold") == 0 ? bold : tall;
        Canvas c;
        sign::DaliClock clock(&c, &f);
        gFakeUs = 7000000;
        clock.start(gFakeUs);
        clock.init();
        for (int i = 0; i < 40 * 6; i++) {
            gFakeUs += 25000;
            clock.tick(gFakeUs);
            clock.step();
            for (int y = 31; y >= 0; y--) {
                for (int x = 0; x < 128; x++) {
                    RGB p = c.px[y][x];
                    putchar(p.r | p.g | p.b ? '#' : '.');
                }
                putchar('\n');
            }
            putchar('\n');
        }
        return 0;
    }
    int bad = check(big, "16x32") + check(tall, "16x32 stretched") + check(bold, "16x32 stretched bold") + check(small, "8x16");
    printf(bad ? "FAIL\n" : "PASS\n");
    return bad != 0;
}
