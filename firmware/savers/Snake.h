#pragma once
//
// Snake that plays itself. The snake hunts the food by the shortest path, but
// only takes it if it could still reach its own tail afterwards; otherwise it
// follows its tail to buy time, and failing that takes whichever move leaves
// it the most room. When it dies (or fills the sign) it flashes and starts
// over.
//
// steer() lets a player take over (a Bluetooth game controller, one day):
// while a player has steered in the last kPlayerHoldUs, the snake goes where
// it was told instead of where the AI would go.

#include "Animation.h"

namespace sign {

class Snake : public Animation {
   public:
    explicit Snake(Canvas* canvas);
    ~Snake() override;
    Snake(const Snake&) = delete;
    Snake& operator=(const Snake&) = delete;

    int getFPS() override { return 0; }  // Goes by the clock.
    void init() override;
    bool step() override;

    /// @brief A player's move: dx, dy each -1, 0 or 1 (one of them 0), with
    /// dy = 1 meaning up the sign.
    void steer(int dx, int dy);

   private:
    static constexpr int kCell = 2;  // Pixels per cell.
    static constexpr uint64_t kMoveUs = 1000000 / 14;
    static constexpr uint64_t kPlayerHoldUs = 30ull * 1000000;

    int w = 0, h = 0, n = 0;  // Grid size in cells.

    // The snake: a ring of cells, tail first.
    uint16_t* body = nullptr;
    int tailIdx = 0;
    int len = 0;
    uint8_t* occ = nullptr;  // 1 where the snake is.
    int food = -1;

    // Scratch for the AI.
    int16_t* dist = nullptr;
    uint16_t* prev = nullptr;
    uint16_t* queue = nullptr;
    uint16_t* path = nullptr;
    uint16_t* simBody = nullptr;
    uint8_t* simOcc = nullptr;

    uint64_t lastMoveUs = 0;
    int dirX = 1, dirY = 0;          // The last move.
    int playerX = 0, playerY = 0;    // The player's last steer.
    uint64_t playerUntilUs = 0;
    bool over = false;
    bool won = false;
    int movesSinceFood = 0;
    uint64_t overAtUs = 0;

    int cellAt(int x, int y) const { return y * w + x; }
    int headCell() const { return body[(tailIdx + len - 1) % n]; }
    int tailCell() const { return body[tailIdx]; }

    void reset();
    void placeFood();
    int neighbor(int cell, int dx, int dy) const;
    void bfs(const uint8_t* blocked, int from);
    int area(const uint8_t* blocked, int from);
    bool tailReachableAfter(int pathLen);
    int chooseMove();
    void move(int next);
    void draw(uint64_t now);
};

}  // namespace sign
