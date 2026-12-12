#include "Snake.h"

#include <stdlib.h>
#include <string.h>

#include "pico/rand.h"

namespace sign {

static const int kDX[4] = {1, 0, -1, 0};
static const int kDY[4] = {0, 1, 0, -1};

Snake::Snake(Canvas* canvas) : Animation(canvas, nullptr) {
    setName("Snake");
    w = (int)canvas->getWidth() / kCell;
    h = (int)canvas->getHeight() / kCell;
    n = w * h;
    body = new uint16_t[n];
    occ = new uint8_t[n];
    dist = new int16_t[n];
    prev = new uint16_t[n];
    queue = new uint16_t[n];
    path = new uint16_t[n];
    simBody = new uint16_t[n];
    simOcc = new uint8_t[n];
}

Snake::~Snake() {
    delete[] body;
    delete[] occ;
    delete[] dist;
    delete[] prev;
    delete[] queue;
    delete[] path;
    delete[] simBody;
    delete[] simOcc;
}

void Snake::init() {
    reset();
    lastMoveUs = nowUs;
}

void Snake::reset() {
    memset(occ, 0, n);
    tailIdx = 0;
    len = 4;
    int y = h / 2;
    for (int i = 0; i < len; i++) {
        body[i] = (uint16_t)cellAt(2 + i, y);
        occ[body[i]] = 1;
    }
    dirX = 1;
    dirY = 0;
    over = false;
    won = false;
    movesSinceFood = 0;
    placeFood();
}

void Snake::placeFood() {
    if (len >= n) {
        food = -1;
        return;
    }
    // A random free cell: try at random, then fall back to the first free.
    for (int tries = 0; tries < 64; tries++) {
        int c = (int)(get_rand_32() % (uint32_t)n);
        if (!occ[c]) {
            food = c;
            return;
        }
    }
    for (int c = 0; c < n; c++) {
        if (!occ[c]) {
            food = c;
            return;
        }
    }
    food = -1;
}

int Snake::neighbor(int cell, int dx, int dy) const {
    int x = cell % w + dx, y = cell / w + dy;
    if (x < 0 || x >= w || y < 0 || y >= h) {
        return -1;
    }
    return cellAt(x, y);
}

/// @brief Breadth-first search from `from` over cells not blocked: fills dist
/// (-1 where unreachable) and prev.
void Snake::bfs(const uint8_t* blocked, int from) {
    for (int i = 0; i < n; i++) {
        dist[i] = -1;
    }
    int qh = 0, qt = 0;
    dist[from] = 0;
    queue[qt++] = (uint16_t)from;
    while (qh < qt) {
        int c = queue[qh++];
        for (int d = 0; d < 4; d++) {
            int nb = neighbor(c, kDX[d], kDY[d]);
            if (nb < 0 || blocked[nb] || dist[nb] >= 0) {
                continue;
            }
            dist[nb] = (int16_t)(dist[c] + 1);
            prev[nb] = (uint16_t)c;
            queue[qt++] = (uint16_t)nb;
        }
    }
}

/// @brief How many cells are reachable from `from`.
int Snake::area(const uint8_t* blocked, int from) {
    bfs(blocked, from);
    int count = 0;
    for (int i = 0; i < n; i++) {
        count += dist[i] >= 0;
    }
    return count;
}

/// @brief Whether, after following path[0..pathLen) (which ends on the
/// food), the snake could still get to its tail.
bool Snake::tailReachableAfter(int pathLen) {
    memcpy(simBody, body, n * sizeof(uint16_t));
    memcpy(simOcc, occ, n);
    int t = tailIdx, l = len;
    for (int i = 0; i < pathLen; i++) {
        int c = path[i];
        bool eats = i == pathLen - 1;
        if (eats) {
            l++;
        } else {
            simOcc[simBody[t]] = 0;
            t = (t + 1) % n;
        }
        simBody[(t + l - 1) % n] = (uint16_t)c;
        simOcc[c] = 1;
    }
    if (l >= n) {
        return true;
    }
    int head = simBody[(t + l - 1) % n];
    int tail = simBody[t];
    simOcc[tail] = 0;  // It moves on as we move.
    simOcc[head] = 0;
    bfs(simOcc, head);
    return dist[tail] >= 0;
}

int Snake::chooseMove() {
    int head = headCell();
    int tail = tailCell();

    // 1. The food, by the shortest path, if the tail is still reachable after.
    if (food >= 0) {
        occ[tail] = 0;  // The tail moves out of the way as we move.
        occ[head] = 0;
        bfs(occ, head);
        occ[tail] = 1;
        occ[head] = 1;
        if (dist[food] > 0) {
            int pathLen = dist[food];
            int c = food;
            for (int i = pathLen - 1; i >= 0; i--) {
                path[i] = (uint16_t)c;
                c = prev[c];
            }
            if (tailReachableAfter(pathLen)) {
                return path[0];
            }
        }
    }

    // 2. Stall: chase the tail the long way round. Of the moves that keep the
    // tail reachable, take the one farthest from it, which shuffles the body
    // until a safe way to the food opens up.
    int best = -1, bestScore = -1;
    for (int d = 0; d < 4; d++) {
        int nb = neighbor(head, kDX[d], kDY[d]);
        if (nb < 0 || (occ[nb] && nb != tail)) {
            continue;
        }
        // One step that doesn't eat (the food, if it's next door, was turned
        // down above as unsafe).
        if (nb == food) {
            continue;
        }
        int nextTail = body[(tailIdx + 1) % n];
        memcpy(simOcc, occ, n);
        simOcc[tail] = 0;
        simOcc[nb] = 0;
        simOcc[nextTail] = 0;  // The tail, which we're trying to reach.
        bfs(simOcc, nb);
        if (dist[nextTail] < 0) {
            continue;
        }
        int score = dist[nextTail];
        if (score > bestScore) {
            bestScore = score;
            best = nb;
        }
    }
    if (best >= 0) {
        return best;
    }

    // 3. Desperate: whichever safe move leaves the most room.
    int bestArea = -1;
    for (int d = 0; d < 4; d++) {
        int nb = neighbor(head, kDX[d], kDY[d]);
        if (nb < 0 || (occ[nb] && nb != tail)) {
            continue;
        }
        memcpy(simOcc, occ, n);
        simOcc[tail] = 0;
        simOcc[nb] = 0;
        int a = area(simOcc, nb);
        if (a > bestArea) {
            bestArea = a;
            best = nb;
        }
    }
    return best;  // -1: nowhere to go.
}

void Snake::steer(int dx, int dy) {
    playerX = dx;
    playerY = dy;
    playerUntilUs = nowUs + kPlayerHoldUs;
}

void Snake::move(int next) {
    int head = headCell();
    dirX = next % w - head % w;
    dirY = next / w - head / w;
    bool eats = next == food;
    movesSinceFood = eats ? 0 : movesSinceFood + 1;
    if (eats) {
        len++;
    } else {
        occ[tailCell()] = 0;
        tailIdx = (tailIdx + 1) % n;
    }
    if (occ[next]) {
        over = true;  // Ran into itself (only a player can do that).
        overAtUs = nowUs;
        return;
    }
    body[(tailIdx + len - 1) % n] = (uint16_t)next;
    occ[next] = 1;
    if (eats) {
        placeFood();
        if (food < 0) {
            over = true;
            won = true;
            overAtUs = nowUs;
        }
    }
}

void Snake::draw(uint64_t now) {
    canvas->clear();
    auto fill = [&](int cell, const RGB& c) {
        int x = (cell % w) * kCell, y = (cell / w) * kCell;
        canvas->fillRect(x, y, x + kCell - 1, y + kCell - 1, c);
    };
    if (food >= 0) {
        // The food twinkles between red and warm white.
        fill(food, (now / 300000) % 2 ? RGB(255, 0, 0) : RGB(255, 180, 120));
    }
    bool flashOff = over && ((now - overAtUs) / 250000) % 2 == 1;
    for (int i = 0; i < len; i++) {
        int c = body[(tailIdx + i) % n];
        RGB col;
        if (over) {
            col = won ? RGB(0, 255, 0) : RGB(255, 0, 0);
        } else if (i == len - 1) {
            col = RGB(200, 255, 200);  // The head.
        } else {
            // Body: green, darker toward the tail.
            col = RGB(0, (uint8_t)(80 + 150 * i / len), 0);
        }
        if (!flashOff) {
            fill(c, col);
        }
    }
}

bool Snake::step() {
    uint64_t now = nowUs;
    if (over) {
        if (now - overAtUs > 2000000) {
            reset();
            lastMoveUs = now;
        }
        draw(now);
        return true;
    }
    while (now - lastMoveUs >= kMoveUs && !over) {
        lastMoveUs += kMoveUs;
        int next;
        if (now < playerUntilUs) {
            int px = playerX, py = playerY;
            if (px == -dirX && py == -dirY) {
                px = dirX;  // Can't turn straight back.
                py = dirY;
            }
            next = neighbor(headCell(), px, py);
        } else {
            next = chooseMove();
        }
        if (next < 0) {
            over = true;
            overAtUs = now;
            break;
        }
        move(next);
        if (!over && movesSinceFood > 3 * n) {
            // Going round in circles with no safe way to the food: call it a
            // game (as a win: it's long by then) and start again.
            over = true;
            won = true;
            overAtUs = now;
        }
    }
    draw(now);
    return true;
}

}  // namespace sign
