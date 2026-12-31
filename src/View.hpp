#pragma once
#include "LevelMap.hpp"

namespace bot {

// The player just before a tick runs.
struct View {
    int tick = 0;
    float x = 0.f, y = 0.f;
    float dx = 0.f, dy = 0.f;          // movement during the last tick
    float floorY = 0.f, ceilY = 300.f; // limits while flying
    bool upsideDown = false;
    bool mini = false;
    Mode mode = Mode::Cube;

    // The second player in dual sections. Both get the same clicks.
    bool dual = false;
    float y2 = 0.f, dy2 = 0.f;
    bool upsideDown2 = false, mini2 = false;
    Mode mode2 = Mode::Cube;

    View second() const {
        View v = *this;
        v.y = y2;
        v.dy = dy2;
        v.upsideDown = upsideDown2;
        v.mini = mini2;
        v.mode = mode2;
        return v;
    }
};

}
