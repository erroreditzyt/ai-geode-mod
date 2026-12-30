#pragma once
// A plain list of everything in the level that matters, sorted by x.
// No Geometry Dash code in here, so it can be tested on its own.
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace bot {

enum class Mode { Cube, Ship, Ball, Ufo, Wave, Robot, Spider, Swing };

inline bool isFlying(Mode m) {
    return m == Mode::Ship || m == Mode::Ufo || m == Mode::Wave || m == Mode::Swing;
}

enum class Kind { Solid, Hazard, Orb, Pad, Portal };

struct Thing {
    Kind kind;
    float minX, minY, maxX, maxY;
    float midX() const { return (minX + maxX) / 2.f; }
    float midY() const { return (minY + maxY) / 2.f; }
};

struct Gap {
    float low, high;
    float size() const { return high - low; }
    float mid() const { return (low + high) / 2.f; }
};

class LevelMap {
    static constexpr float COLUMN = 60.f;
    std::vector<Thing> m_things;
    std::vector<std::vector<int>> m_columns;
    float m_startX = 0.f;

    int column(float x) const {
        int last = static_cast<int>(m_columns.size()) - 1;
        return std::clamp(static_cast<int>(std::floor((x - m_startX) / COLUMN)), 0, std::max(last, 0));
    }

public:
    void add(Thing const& t) { m_things.push_back(t); }
    std::vector<Thing> const& things() const { return m_things; }

    int count(Kind kind) const {
        return static_cast<int>(std::count_if(m_things.begin(), m_things.end(), [&](auto& t) { return t.kind == kind; }));
    }

    // Call once after the last add().
    void build() {
        m_columns.clear();
        if (m_things.empty()) return;
        float end = m_things[0].maxX;
        m_startX = m_things[0].minX;
        for (auto& t : m_things) {
            m_startX = std::min(m_startX, t.minX);
            end = std::max(end, t.maxX);
        }
        // Objects parked very far away must not create millions of columns.
        size_t columns = static_cast<size_t>(std::min((end - m_startX) / COLUMN + 1.f, 200000.f));
        m_columns.resize(columns);
        for (int i = 0; i < static_cast<int>(m_things.size()); i++) {
            for (int c = column(m_things[i].minX); c <= column(m_things[i].maxX); c++) m_columns[c].push_back(i);
        }
    }

    // Calls func(thing) for everything touching [fromX, toX]. May repeat a thing.
    template <class Func>
    void forEachIn(float fromX, float toX, Func&& func) const {
        if (m_columns.empty()) return;
        for (int c = column(fromX); c <= column(toX); c++) {
            for (int i : m_columns[c]) {
                auto& t = m_things[i];
                if (t.maxX >= fromX && t.minX <= toX) func(t);
            }
        }
    }

    // The open vertical spaces between low and high in this slice of the level.
    std::vector<Gap> gaps(float fromX, float toX, float low, float high) const {
        std::vector<Gap> walls;
        forEachIn(fromX, toX, [&](Thing const& t) {
            if (t.kind == Kind::Solid || t.kind == Kind::Hazard) walls.push_back({ t.minY, t.maxY });
        });
        std::sort(walls.begin(), walls.end(), [](Gap const& a, Gap const& b) { return a.low < b.low; });
        std::vector<Gap> open;
        float y = low;
        for (auto& w : walls) {
            if (w.low > y) open.push_back({ y, std::min(w.low, high) });
            y = std::max(y, w.high);
            if (y >= high) break;
        }
        if (y < high) open.push_back({ y, high });
        return open;
    }
};

}
