// Runs the solver against a small made-up simulator (not GD's real physics).
//   g++ -std=c++23 -O2 -Isrc tests/solver_test.cpp src/Solver.cpp -o solver_test && ./solver_test
#include "Solver.hpp"
#include <cstdio>
#include <set>
#include <string>
#include <tuple>
using namespace bot;

struct Sim {
    LevelMap const& map; float endX; std::vector<std::pair<float, Mode>> modes;
    struct S { float x = 0, y = 15, vy = 0; bool flip = false, last = false, buffer = false; Mode mode = Mode::Cube; float dy = 0; } s;
    static constexpr float DT = 1.f / 240, VX = 311.58f;
    Mode modeAt(float x) { Mode m = Mode::Cube; for (auto& p : modes) if (x >= p.first) m = p.second; return m; }
    // 0 alive, 1 dead, 2 won
    int step(bool hold) {
        bool press = hold && !s.last; s.last = hold;
        if (press) s.buffer = true; if (!hold) s.buffer = false;
        s.mode = modeAt(s.x); float oldY = s.y; bool fly = isFlying(s.mode);
        if (!fly && s.mode == Mode::Cube) s.flip = false;
        float g = s.flip ? -1 : 1, top = 300;
        if (s.mode == Mode::Wave) s.vy = hold ? VX : -VX;
        else if (s.mode == Mode::Ship) s.vy = std::clamp(s.vy + (hold ? 900.f : -900.f) * DT, -400.f, 400.f);
        else if (s.mode == Mode::Ufo) { s.vy = std::max(s.vy - 1800 * DT, -400.f); if (press) s.vy = 370; }
        else if (s.mode == Mode::Swing) { if (press) s.flip = !s.flip; g = s.flip ? -1 : 1; s.vy = std::clamp(s.vy - g * 1100 * DT, -400.f, 400.f); }
        else s.vy = std::clamp(s.vy - g * 2900 * DT, -810.f, 810.f);
        s.y += s.vy * DT; s.x += VX * DT;
        bool ground = false;
        auto land = [&](float y) { s.y = y; s.vy = 0; ground = true; };
        if (s.y < 15) land(15);
        if (s.y > top - 15 && (fly || s.mode == Mode::Ball)) land(top - 15);
        int res = 0; float r = s.mode == Mode::Wave ? 5 : 15;
        map.forEachIn(s.x - 15, s.x + 15, [&](Thing const& t) {
            if (s.x + r <= t.minX || s.x - r >= t.maxX || s.y + r <= t.minY || s.y - r >= t.maxY) return;
            if (t.kind == Kind::Hazard || (t.kind == Kind::Solid && s.mode == Mode::Wave)) { res = 1; return; }
            if (t.kind == Kind::Orb && s.buffer) { s.vy = 610; s.buffer = false; return; }
            if (t.kind != Kind::Solid) return;
            if (oldY - r >= t.maxY - 9) land(t.maxY + r);
            else if ((fly || s.mode == Mode::Ball) && oldY + r <= t.minY + 9) land(t.minY - r);
            else res = 1;
        });
        if (ground && s.buffer && !fly) {
            if (s.mode == Mode::Ball) { s.flip = !s.flip; s.buffer = false; }
            else { s.vy = 610; }
        }
        s.dy = s.y - oldY;
        return res ? res : s.x >= endX ? 2 : 0;
    }
};

bool run(char const* name, LevelMap map, float end, std::vector<std::pair<float, Mode>> modes, int limit, bool drift = false, int quitAfter = 0) {
    map.build(); Solver solver; solver.begin(map, 7);
    Sim sim{ map, end, modes, {} }; std::vector<Sim::S> saves; int replays = 0; long ticks = 0; bool exact = false;
    while (solver.tries() < limit) {
        if (quitAfter && solver.tries() == quitAfter) {
            // Close the game, open it again and go on from the saved clicks.
            int before = solver.bestTick(); auto saved = solver.best(); solver.begin(map, 99); solver.loadRun(saved);
            sim.s = {}; int i = 0; while (!sim.step(i < (int)saved.size() && saved[i])) i++;
            solver.onReplayDeath(i); saves.clear(); quitAfter = 0;
            if (i < before) { std::printf("FAIL %s forgot progress (%d < %d)\n", name, i, before); return false; }
        }
        int base = solver.baseTick(); if (!exact) saves.resize(solver.checkpointCount());
        int t = base;
        if (exact) { sim.s = {}; for (int i = 0; i < base; i++) sim.step(solver.best()[i]); }
        else sim.s = saves.empty() ? Sim::S{} : saves.back();
        if (drift && !exact && !saves.empty()) sim.s.y += .3f; // a checkpoint that loads slightly wrong
        solver.startTry(); int res = 0;
        while (!res) {
            if (solver.wantsCheckpoint(t)) { saves.push_back(sim.s); solver.checkpointPlaced(t); }
            View v; v.tick = t; v.x = sim.s.x; v.y = sim.s.y; v.dx = Sim::VX * Sim::DT; v.dy = sim.s.dy; v.upsideDown = sim.s.flip; v.mode = sim.modeAt(sim.s.x);
            res = sim.step(solver.decide(v)); t++; ticks++;
        }
        if (res == 1) { solver.onDeath(t - 1); continue; }
        solver.onWin(); sim.s = {}; int i = 0; res = 0;
        while (!res) { res = sim.step(i < (int)solver.best().size() && solver.best()[i]); i++; }
        if (res == 2) { std::printf("PASS %-18s tries=%d ticks=%ld replays=%d\n", name, solver.tries(), ticks, replays + 1); return true; }
        solver.onReplayDeath(i - 1); saves.clear(); if (++replays >= 3) exact = true;
    }
    std::printf("FAIL %-18s stuck at tick %d after %d tries\n", name, solver.bestTick(), solver.tries()); return false;
}

// Tries (nearly) every possible run, to prove a made-up level can be beaten at all.
int furthest(LevelMap map, float end, std::vector<std::pair<float, Mode>> modes) {
    map.build(); Sim sim{ map, end, modes, {} }; std::vector<Sim::S> now{ {} };
    for (int t = 0;; t++) {
        std::vector<Sim::S> next; std::set<std::tuple<int, int, bool>> seen;
        for (auto& s : now) for (bool hold : { false, true }) {
            sim.s = s; int res = sim.step(hold); if (res == 2) return -1;
            if (!res && seen.insert({ int(sim.s.y * 3), int(sim.s.vy / 8), sim.s.last }).second) next.push_back(sim.s);
        }
        if (next.empty()) return t;
        now = std::move(next);
    }
}

int main(int argc, char** argv) {
    std::mt19937 rng(argc > 1 ? std::atoi(argv[1]) : 3); auto r = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    auto spike = [](LevelMap& m, float x, float y = 0) { m.add({ Kind::Hazard, x + 12, y + 6, x + 18, y + 18 }); };
    auto corridor = [&](LevelMap& m, float from, float to, float size, float move) {
        float y = 130; for (float x = from; x < to; x += 60) { y = std::clamp(y + r(-move, move), 40.f, 260.f - size);
            m.add({ Kind::Hazard, x, 0, x + 60, y }); m.add({ Kind::Hazard, x, y + size, x + 60, 300 }); } };
    bool ok = true;
    { LevelMap m; for (float x = 600; x < 9000; x += r(170, 420)) { int n = 1 + rng() % 3; for (int i = 0; i < n; i++) spike(m, x + i * 30); } ok &= run("cube spikes", m, 9500, {}, 20000); }
    { LevelMap m; for (float x = 600; x < 6000; x += 390) { for (int i = 0; i < 7; i++) spike(m, x + i * 30); m.add({ Kind::Solid, x + 60, 0, x + 90, 30 }); m.add({ Kind::Solid, x + 165, 0, x + 195, 60 }); } ok &= run("cube platforms", m, 6500, {}, 20000); }
    { LevelMap m; for (float x = 600; x < 5000; x += 500) { for (int i = 0; i < 7; i++) spike(m, x + i * 30); m.add({ Kind::Orb, x + 85, 40, x + 115, 75 }); } ok &= run("cube orbs", m, 5500, {}, 20000); }
    { LevelMap m; corridor(m, 500, 7000, 85, 22); ok &= run("ship", m, 7500, { { 300, Mode::Ship } }, 20000); }
    { LevelMap m; corridor(m, 500, 7000, 48, 34); ok &= run("wave", m, 7500, { { 300, Mode::Wave } }, 20000); }
    { LevelMap m; corridor(m, 500, 6000, 120, 16); ok &= run("ufo", m, 6500, { { 300, Mode::Ufo } }, 20000); }
    { LevelMap m; corridor(m, 500, 6000, 95, 20); // nearly frame perfect all the way: allowed to fail
      if (furthest(m, 6500, { { 300, Mode::Ufo } }) < 0) run("ufo (extreme)", m, 6500, { { 300, Mode::Ufo } }, 20000); }
    { LevelMap m; corridor(m, 500, 6000, 95, 20); ok &= run("swing", m, 6500, { { 300, Mode::Swing } }, 20000); }
    { LevelMap m; for (float x = 700; x < 7000; x += r(150, 330)) spike(m, x, rng() % 2 ? 0 : 276); ok &= run("ball", m, 7500, { { 300, Mode::Ball } }, 20000); }
    { LevelMap m; for (float x = 600; x < 2500; x += r(200, 400)) spike(m, x); corridor(m, 3000, 5000, 85, 20); corridor(m, 5400, 7000, 50, 30);
      ok &= run("mixed", m, 7500, { { 2700, Mode::Ship }, { 5200, Mode::Wave } }, 20000);
      ok &= run("mixed, bad saves", m, 7500, { { 2700, Mode::Ship }, { 5200, Mode::Wave } }, 40000, true);
      ok &= run("mixed, resumed", m, 7500, { { 2700, Mode::Ship }, { 5200, Mode::Wave } }, 20000, false, 5); }
    return ok ? 0 : 1;
}
