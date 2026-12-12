#pragma once
//
// Tetris on its side, playing itself: pieces come in at the left and fall to
// the right, onto the floor at the sign's right edge. The well is 10 cells
// across (the sign's 32 px height, 3 px a cell) and 42 deep. For each new
// piece the AI tries every rotation and position and picks the best by the
// usual heuristic (low stack, few holes, flat top, clear lines), then slides
// and turns the piece there as it falls. Game over fades out and starts again.
//
// input() lets a player take over (a Bluetooth game controller, one day): for
// kPlayerHoldUs after a key, the AI leaves the piece alone.

#include "Animation.h"

namespace sign {

class SideTetris : public Animation {
   public:
    enum class Key { Up, Down, Rotate, Drop };

    explicit SideTetris(Canvas* canvas);
    SideTetris(const SideTetris&) = delete;
    SideTetris& operator=(const SideTetris&) = delete;

    int getFPS() override { return 0; }  // Goes by the clock.
    void init() override;
    bool step() override;

    /// @brief A player's key. Up/Down move the piece across the well (up and
    /// down the sign).
    void input(Key key);

   private:
    static constexpr int kCols = 10;   // Across the well (up the sign).
    static constexpr int kDepth = 42;  // Down the well (left to right).
    static constexpr int kCell = 3;
    static constexpr uint64_t kFallUs = 90000;    // Per cell.
    static constexpr uint64_t kClearUs = 350000;  // Full lines flash this long.
    static constexpr uint64_t kOverUs = 2500000;
    static constexpr uint64_t kPlayerHoldUs = 30ull * 1000000;

    struct Cell {
        int8_t c, d;
    };

    uint8_t board[kDepth][kCols];  // 0 empty, else piece type + 1.

    int type = 0, rot = 0, pc = 0, pd = 0;  // The falling piece.
    int targetRot = 0, targetC = 0;
    bool dropping = false;  // A player hit Drop.
    uint64_t lastFallUs = 0;
    uint64_t lastMoveUs = 0;
    uint64_t playerUntilUs = 0;
    bool clearing = false;
    uint64_t clearAtUs = 0;
    bool full[kDepth];
    bool over = false;
    uint64_t overAtUs = 0;
    uint32_t bag = 0;  // Piece types left in this bag of seven.

    static const Cell* shape(int type, int rot);
    bool fits(int type, int rot, int c, int d) const;
    void place(uint8_t b[kDepth][kCols], int type, int rot, int c, int d) const;
    void spawn();
    void plan();
    int score(uint8_t b[kDepth][kCols]) const;
    void lock();
    void removeFullLines();
    void draw(uint64_t now);
};

}  // namespace sign
