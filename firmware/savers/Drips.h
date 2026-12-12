#pragma once
//
// Drips: colored drops with fading tails falling down every column of the
// sign, each at its own speed, like StrandTest's `d` but down the sign's
// columns. A calm screensaver.

#include "Animation.h"

namespace sign {

class Drips : public Animation {
   public:
    explicit Drips(Canvas* canvas);
    ~Drips() override;
    Drips(const Drips&) = delete;
    Drips& operator=(const Drips&) = delete;

    int getFPS() override { return 0; }  // Goes by the clock.
    void init() override;
    bool step() override;

   private:
    struct Drop {
        int32_t headMilli;  // Head position, in thousandths of a pixel from the top.
        int16_t len;        // Tail length, pixels.
        int16_t speed;      // Pixels a second.
        RGB color;
    };
    Drop* drops = nullptr;  // One per column.
    int columns = 0;
    int rows = 0;

    void newDrop(Drop& d, bool anywhere);
};

}  // namespace sign
