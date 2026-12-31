#pragma once
// A plain list of everything in the level that matters, sorted by x.
// No Geometry Dash code in here, so it can be tested on its own.
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace bot {

enum class Mode { Cube, Ship, Ball, Ufo, Wave, Robot, Spider, Swing };

inline bool isFlying(Mode m) {
    return m == Mode::Ship || m == Mode::Ufo || m == Mode::Wave || m == Mode::Swing;
}

enum class Kind { Solid, Hazard, Orb, Pad, Portal };

// What a portal does, as far as it can be planned with.
enum class Effect { Unknown, FlipOn, FlipOff, FlipSwap, ToMode, ToBig, ToMini };

struct Thing {
    Kind kind;
    float minX, minY, maxX, maxY;
    float vx = 0.f, vy = 0.f; // movement per tick, for moving objects
    Effect effect = Effect::Unknown; // of a portal
    Mode toMode = Mode::Cube;
    int gate = -1; // portals the route has to go through: which group it belongs to
    int type = 0; // which orb or pad it is, they all throw the player differently
    // Its real shape inside that box. With neither of these it fills the box.
    float radius = 0.f;                         // round, like a saw
    int corners = 0;                            // slopes (3) and tilted boxes (4), in order
    std::array<std::pair<float, float>, 4> at{};
    int slope = 0;                              // 1 = floor, -1 = ceiling, 0 = not a slope
    float trim = 0.f;                           // this much closer turned out to be fine

    float midX() const { return (minX + maxX) / 2.f; }
    float midY() const { return (minY + maxY) / 2.f; }

    void shift(float x, float y) {
        minX += x; maxX += x;
        minY += y; maxY += y;
        for (int i = 0; i < corners; i++) { at[i].first += x; at[i].second += y; }
    }

    // Does a square player of this half size touch it?
    bool hits(float x, float y, float sizeX, float sizeY) const {
        sizeX -= trim;
        sizeY -= trim;
        if (sizeX <= 0.f || sizeY <= 0.f) return false;
        if (x + sizeX <= minX || x - sizeX >= maxX || y + sizeY <= minY || y - sizeY >= maxY) return false;
        if (radius > 0.f) {
            float const dx = std::max(std::abs(midX() - x) - sizeX, 0.f), dy = std::max(std::abs(midY() - y) - sizeY, 0.f);
            return dx * dx + dy * dy < radius * radius;
        }
        for (int i = 0; i < corners; i++) {
            // Is there a gap between them, seen along this side?
            auto [ax, ay] = at[i];
            auto [bx, by] = at[(i + 1) % corners];
            float const nx = by - ay, ny = ax - bx;
            float low = 1e30f, high = -1e30f;
            for (int k = 0; k < corners; k++) {
                float const d = (at[k].first - x) * nx + (at[k].second - y) * ny;
                low = std::min(low, d);
                high = std::max(high, d);
            }
            float const reach = std::abs(nx) * sizeX + std::abs(ny) * sizeY;
            if (low >= reach || high <= -reach) return false;
        }
        return true;
    }

    // Height of a slope's surface here.
    float surface(float x) const {
        auto [ax, ay] = at[0];
        auto [bx, by] = at[1];
        float const part = bx != ax ? std::clamp((x - ax) / (bx - ax), 0.f, 1.f) : 0.f;
        return ay + (by - ay) * part;
    }

    // The part of it between two x positions, from bottom to top.
    std::pair<float, float> span(float fromX, float toX) const {
        float const at0 = std::clamp(midX(), fromX, toX);
        if (radius > 0.f) {
            float const away = at0 - midX(), half = std::sqrt(std::max(radius * radius - away * away, 0.f));
            return { midY() - half, midY() + half };
        }
        if (slope) {
            float const a = surface(fromX), b = surface(toX);
            return slope > 0 ? std::pair{ minY, std::max(a, b) } : std::pair{ std::min(a, b), maxY };
        }
        return { minY, maxY };
    }
};

struct Gap {
    float low, high;
    float size() const { return high - low; }
    float mid() const { return (low + high) / 2.f; }
};

class LevelMap {
public:
    struct Gate { float minX, maxX; Mode mode; };

private:
    static constexpr float COLUMN = 60.f;
    std::vector<Thing> m_things;
    std::vector<std::vector<int>> m_columns;
    float m_startX = 0.f;
    std::vector<Gate> m_gates;

    int column(float x) const {
        int last = static_cast<int>(m_columns.size()) - 1;
        return std::clamp(static_cast<int>(std::floor((x - m_startX) / COLUMN)), 0, std::max(last, 0));
    }

    void findGates() {
        m_gates.clear();
        std::vector<Thing*> portals;
        for (auto& t : m_things) {
            t.gate = -1;
            if (t.kind == Kind::Portal && t.effect == Effect::ToMode) portals.push_back(&t);
        }
        std::sort(portals.begin(), portals.end(), [](Thing* a, Thing* b) { return a->midX() < b->midX(); });
        for (auto t : portals) {
            if (m_gates.empty() || t->midX() > m_gates.back().maxX + 20.f || t->toMode != m_gates.back().mode) m_gates.push_back({ t->minX, t->maxX, t->toMode });
            m_gates.back().maxX = std::max(m_gates.back().maxX, t->maxX);
            t->gate = static_cast<int>(m_gates.size()) - 1;
        }
    }

public:
    void add(Thing const& t) { m_things.push_back(t); }
    std::vector<Thing> const& things() const { return m_things; }
    std::vector<Thing>& things() { return m_things; }

    int count(Kind kind) const {
        return static_cast<int>(std::count_if(m_things.begin(), m_things.end(), [&](auto& t) { return t.kind == kind; }));
    }

    // Call once after the last add().
    void build() {
        m_columns.clear();
        findGates();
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

    // Gamemode portals show where the level really goes. Portals at the same place
    // are one gate: going through any of them is enough.
    std::vector<Gate> const& gates() const { return m_gates; }
    void dropGate(int gate) { for (auto& t : m_things) if (t.gate == gate) t.gate = -1; }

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

    template <class Func>
    void change(float fromX, float toX, Func&& func) {
        if (m_columns.empty()) return;
        for (int c = column(fromX); c <= column(toX); c++) for (int i : m_columns[c]) func(m_things[i]);
    }

    // The open vertical spaces between low and high that these walls leave.
    static std::vector<Gap> openGaps(std::vector<Gap> walls, float low, float high) {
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
