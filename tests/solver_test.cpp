// Runs the solver against a small made-up simulator (not GD's real physics).
//   g++ -std=c++23 -O2 -Isrc tests/solver_test.cpp src/Solver.cpp src/Planner.cpp -o solver_test && ./solver_test
#include "Solver.hpp"
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <tuple>
using namespace bot;

// A thing that swings up and down.
struct Mover {
    Thing thing; float size, speed, phase;
    Thing at(int tick) const { Thing t = thing; float d = size * std::sin(phase + tick * speed); t.minY += d; t.maxY += d; return t; }
};

struct Sim {
    LevelMap const& map; float endX; std::vector<std::pair<float, Mode>> modes;
    struct S { float x = 0, y = 15, vy = 0; bool flip = false, last = false, buffer = false; Mode mode = Mode::Cube; float dy = 0; int boost = 0; int tick = 0;
        float y2 = 285, vy2 = 0, dy2 = 0; bool flip2 = true, last2 = false, buffer2 = false; int boost2 = 0; float riding = 0; int turned = -1; } s; // turned: gamemode from a portal
    bool dual = false, lag = false, late = false, portals = false; // portals: the map can turn gravity around
    std::vector<Mover> movers;
    void swap() { std::swap(s.y, s.y2); std::swap(s.vy, s.vy2); std::swap(s.dy, s.dy2); std::swap(s.flip, s.flip2); std::swap(s.last, s.last2); std::swap(s.buffer, s.buffer2); std::swap(s.boost, s.boost2); }
    int step(bool hold) {
        s.tick++;
        float x = s.x; int a = body(hold);
        if (!dual || a) return a;
        s.x = x; swap(); a = body(hold); swap(); return a;
    }
    static constexpr float DT = 1.f / 240, VX = 311.58f;
    Mode modeAt(float x) { Mode m = Mode::Cube; for (auto& p : modes) if (x >= p.first) m = p.second; return m; }
    // 0 alive, 1 dead, 2 won
    int body(bool hold) {
        bool press = hold && !s.last; bool before = s.last; s.last = hold;
        if ((lag || late) && !dual && (s.mode == Mode::Wave || s.mode == Mode::Ship)) hold = before; // a click that works one tick later
        if (press) s.buffer = true; if (!hold) s.buffer = false;
        s.mode = s.turned >= 0 ? Mode(s.turned) : modeAt(s.x); float oldY = s.y; bool fly = isFlying(s.mode);
        if (!dual && !portals && !fly && (s.mode == Mode::Cube || s.mode == Mode::Robot)) s.flip = false;
        float g = s.flip ? -1 : 1, top = 300;
        if (s.mode == Mode::Wave) s.vy = hold ? VX : -VX;
        else if (s.mode == Mode::Ship) s.vy = std::clamp(s.vy + (hold ? 900.f : -900.f) * g * DT, -400.f, 400.f);
        else if (s.mode == Mode::Ufo) { s.vy = std::max(s.vy - 1800 * DT, -400.f); if (press) s.vy = 370; }
        else if (s.mode == Mode::Swing) { if (press) s.flip = !s.flip; g = s.flip ? -1 : 1; s.vy = std::clamp(s.vy - g * 1100 * DT, -400.f, 400.f); }
        else if (s.mode == Mode::Robot && s.boost > 0 && hold) { s.boost--; s.vy = 340 * g; }
        else s.vy = std::clamp(s.vy - g * 2900 * DT, -810.f, 810.f);
        s.y += s.vy * DT; s.x += VX * DT;
        bool ground = false, padded = false;
        auto land = [&](float y) { s.y = y; s.vy = 0; ground = true; };
        if (s.y < 15) land(15);
        if (s.y > top - 15 && (fly || dual || s.mode == Mode::Ball || s.mode == Mode::Spider)) land(top - 15);
        if (!hold) s.boost = 0;
        int res = 0; float r = s.mode == Mode::Wave ? 5 : 15;
        // Slopes: every gamemode slides on them at its own height and leaves them with its own speed.
        float wasRiding = s.riding; s.riding = 0;
        auto slide = [&](Thing const& t) {
            if (!t.slope || t.kind != Kind::Solid || s.mode == Mode::Wave) return;
            float side = t.slope, rise = (t.at[1].second - t.at[0].second) / 60, above = 15 * std::sqrt(1 + rise * rise) + (s.mode == Mode::Ship ? 1 : s.mode == Mode::Ball ? -1 : 0);
            if (s.x < t.minX || s.x > t.maxX) return;
            float height = (s.y - t.surface(s.x)) * side;
            if (height > above + (wasRiding != 0 && rise * side < 0 && !fly && s.vy * g <= 0 ? 2.f : 0.f)) return;
            if (height < above - 16) { res = 1; return; }
            if (s.mode == Mode::Cube && side != g) { res = 1; return; }
            s.y = t.surface(s.x) + above * side; s.vy = rise * VX; s.riding = rise * VX + .001f; ground = true;
        };
        auto touch = [&](Thing const& t) {
            if (t.slope && s.mode != Mode::Wave) return;
            if (t.kind == Kind::Portal && portals) {
                if (!t.hits(s.x, s.y, r, r)) return;
                if (t.effect == Effect::ToMode) { s.turned = int(t.toMode); return; }
                bool to = t.effect == Effect::FlipOn ? true : t.effect == Effect::FlipOff ? false : s.flip;
                if (to != s.flip) { s.flip = to; s.vy *= .5f; ground = false; }
                return;
            }
            if (!t.hits(s.x, s.y, r, r)) return;
            if (t.kind == Kind::Hazard || (t.kind == Kind::Solid && s.mode == Mode::Wave)) { res = 1; return; }
            if (t.kind == Kind::Orb && s.buffer && !ground) { s.vy = t.type == 1 ? 440 : 610; s.buffer = false; return; }
            if (t.kind == Kind::Pad) { s.vy = 860; padded = true; return; }
            if (t.kind != Kind::Solid) return;
            if (oldY - r >= t.maxY - 9 && !(portals && s.flip && s.mode == Mode::Cube)) land(t.maxY + r);
            else if ((fly || s.mode == Mode::Ball || (portals && s.flip)) && oldY + r <= t.minY + 9) land(t.minY - r);
            else res = 1;
        };
        map.forEachIn(s.x - 15, s.x + 15, slide);
        if (wasRiding != 0 && s.riding == 0 && !fly && s.vy == wasRiding - .001f) s.vy *= 1.2f; // thrown off the end
        map.forEachIn(s.x - 15, s.x + 15, touch);
        for (auto& m : movers) if (std::abs(m.thing.minX - s.x) < 100) touch(m.at(s.tick));
        if (ground && s.buffer && !fly && !padded) {
            if (s.mode == Mode::Ball) { s.flip = !s.flip; s.buffer = false; }
            else if (s.mode == Mode::Robot) { s.vy = 340 * g; s.boost = 60; s.buffer = false; }
            else if (s.mode == Mode::Spider) { // jumps straight to the other side
                s.flip = !s.flip; s.buffer = false; s.y = s.flip ? top - 15 : 15; s.vy = 0;
                map.forEachIn(s.x - 15, s.x + 15, [&](Thing const& t) { if (t.kind == Kind::Hazard && s.x + 15 > t.minX && s.x - 15 < t.maxX && s.y + 15 > t.minY && s.y - 15 < t.maxY) res = 1; });
            }
            else { s.vy = 610 * g + (s.riding != 0 ? std::max(0.f, s.vy * g) * g * .8f : 0.f); s.riding = 0; }
        }
        s.dy = s.y - oldY;
        return res ? res : s.x >= endX ? 2 : 0;
    }
};

uint32_t seed = 7; // of the solver
bool lagging = false;
bool sideways = false;
float roughness = 1.f; // how wrong bad checkpoints are

bool run(char const* name, LevelMap map, float end, std::vector<std::pair<float, Mode>> modes, int limit, bool drift = false, int quitAfter = 0, bool dual = false, std::vector<Mover> movers = {}, bool live = true) {
    map.build(); Solver solver; solver.begin(map, seed);
    if (getenv("BOXES")) { LevelMap plain; for (auto t : map.things()) { t.radius = 0; t.corners = t.slope = 0; plain.add(t); } plain.build(); solver.begin(plain, seed); } // how it was before 1.9.0
    Sim sim{ map, end, modes, {} }; sim.dual = dual; sim.portals = map.count(Kind::Portal) > 0; sim.lag = lagging; sim.movers = movers; std::vector<Sim::S> saves;
    if (live && !movers.empty()) solver.setLookup([&](View const& v, std::vector<Thing>& out) {
        for (auto& m : movers) if (std::abs(m.thing.minX - v.x) < 420) {
            Thing t = m.at(sim.s.tick); t.vy = t.minY - m.at(sim.s.tick - 6).minY; t.vy /= 6; out.push_back(t);
        }
    }); solver.setCalm(getenv("CALM") ? std::atoi(getenv("CALM")) : 8); int replays = 0; long ticks = 0; bool exact = false;
    while (solver.tries() < limit) {
        if (quitAfter && solver.tries() == quitAfter) {
            // Close the game, open it again and go on from the saved clicks.
            int before = solver.bestTick(); auto saved = solver.best(); solver.begin(map, 99); solver.setCalm(8); solver.loadRun(saved);
            sim.s = {}; int i = 0; while (!sim.step(i < (int)saved.size() && saved[i])) i++;
            solver.onReplayDeath(i); saves.clear(); quitAfter = 0;
            if (i < before) { std::printf("FAIL %s forgot progress (%d < %d)\n", name, i, before); return false; }
        }
        int base = solver.baseTick(); if (!exact) saves.resize(solver.checkpointCount());
        int t = base;
        if (exact) { sim.s = {}; for (int i = 0; i < base; i++) sim.step(solver.best()[i]); }
        else sim.s = saves.empty() ? Sim::S{} : saves.back();
        if (drift && !exact && !saves.empty()) { // a checkpoint that loads slightly wrong, always in the same way
            float const way = base * 7919 % 2 ? 1.f : -1.f;
            if (sideways) sim.s.x += way * 3.f; else // only forwards or back: the height still looks right
            {
            sim.s.y += .3f * way * roughness; if (std::abs(sim.s.vy) > 1.f) sim.s.vy += 8.f * way;
            }
        }
        sim.late = drift && !exact && !saves.empty() && roughness > 5.f && base % 4 < 2; // half of them also take clicks one tick late
        solver.startTry(); int res = 0;
        while (!res) {
            if (solver.wantsCheckpoint(t)) { saves.push_back(sim.s); solver.checkpointPlaced(t); }
            View v; v.tick = t; v.x = sim.s.x; v.y = sim.s.y; v.dx = Sim::VX * Sim::DT; v.dy = sim.s.dy; v.floorY = 0; v.upsideDown = sim.s.flip; v.mode = v.mode2 = sim.s.turned >= 0 ? Mode(sim.s.turned) : sim.modeAt(sim.s.x); v.dual = dual; v.y2 = sim.s.y2; v.dy2 = sim.s.dy2; v.upsideDown2 = sim.s.flip2;
            res = sim.step(solver.decide(v)); t++; ticks++;
        }
        if (getenv("VERBOSE") && solver.tries() % std::atoi(getenv("VERBOSE")) == 0) std::printf("  try %d base %d died %d best %d stage %d repairs %d\n", solver.tries(), base, t - 1, solver.bestTick(), solver.stuckLevel(), solver.repairs());
        if (getenv("REPORT") && solver.tries() == std::atoi(getenv("REPORT"))) std::puts(solver.report().c_str());
        if (res == 1) { solver.onDeath(t - 1); continue; }
        solver.onWin(); sim.late = false; sim.s = {}; int i = 0; res = 0;
        while (!res) { res = sim.step(i < (int)solver.best().size() && solver.best()[i]); i++; }
        if (res == 2) {
            auto& best = solver.best(); std::vector<int> presses; for (int k = 1; k < (int)best.size(); k++) if (best[k] && !best[k - 1]) presses.push_back(k);
            int peak = 0; for (size_t a = 0, b = 0; b < presses.size(); b++) { while (presses[b] - presses[a] >= 240) a++; peak = std::max(peak, int(b - a) + 1); }
            std::printf("PASS %-23s tries=%d ticks=%ld replays=%d clicks=%zu cps=%d\n", name, solver.tries(), ticks, replays + 1, presses.size(), peak); return true; }
        solver.onReplayDeath(i - 1); saves.clear(); if (++replays >= 3) exact = true;
    }
    std::printf("FAIL %-23s stuck at tick %d after %d tries\n", name, solver.bestTick(), solver.tries()); return false;
}

// Tries (nearly) every possible run, to prove a made-up level can be beaten at all.
int furthest(LevelMap map, float end, std::vector<std::pair<float, Mode>> modes, bool dual = false) {
    map.build(); Sim sim{ map, end, modes, {} }; sim.dual = dual; sim.portals = map.count(Kind::Portal) > 0; std::vector<Sim::S> now{ {} };
    // Ships have endless slightly different paths, so look at those a bit more roughly.
    float const fine = !modes.empty() && modes[0].second == Mode::Ship ? .7f : 3.f;
    for (int t = 0;; t++) {
        std::vector<Sim::S> next; std::set<std::tuple<int, int, bool, int, int>> seen;
        for (auto& s : now) for (bool hold : { false, true }) {
            sim.s = s; int res = sim.step(hold); if (res == 2) return -1;
            if (!res && seen.insert({ int(sim.s.y * fine), int(sim.s.vy * fine / 24), sim.s.last * 2 + sim.s.flip + 4 * sim.s.turned, int(sim.s.y2 * fine) * dual, int(sim.s.vy2 * fine / 24) * dual }).second) next.push_back(sim.s);
        }
        if (next.empty()) return t;
        now = std::move(next);
    }
}

int main(int argc, char** argv) {
    if (argc > 1) seed = static_cast<uint32_t>(std::atoi(argv[1])) * 31 + 7;
    std::mt19937 rng(argc > 1 ? std::atoi(argv[1]) : 3); auto r = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    auto spike = [](LevelMap& m, float x, float y = 0) { m.add({ Kind::Hazard, x + 12, y + 6, x + 18, y + 18 }); };
    auto corridor = [&](LevelMap& m, float from, float to, float size, float move) {
        float y = 130; for (float x = from; x < to; x += 60) { y = std::clamp(y + r(-move, move), 40.f, 260.f - size);
            m.add({ Kind::Hazard, x, 0, x + 60, y }); m.add({ Kind::Hazard, x, y + size, x + 60, 300 }); } };
    bool ok = true, live = argc < 3; lagging = getenv("LAG"); // a second argument turns off looking at moving objects
    { LevelMap m; for (float x = 600; x < 9000; x += r(170, 420)) { int n = 1 + rng() % 3; for (int i = 0; i < n; i++) spike(m, x + i * 30); } ok &= run("cube spikes", m, 9500, {}, 20000); }
    { LevelMap m; for (float x = 600; x < 6000; x += 390) { for (int i = 0; i < 7; i++) spike(m, x + i * 30); m.add({ Kind::Solid, x + 60, 0, x + 90, 30 }); m.add({ Kind::Solid, x + 165, 0, x + 195, 60 }); } ok &= run("cube platforms", m, 6500, {}, 20000); }
    { LevelMap m; for (float x = 600; x < 5000; x += 500) { for (int i = 0; i < 7; i++) spike(m, x + i * 30); m.add({ Kind::Orb, x + 85, 40, x + 115, 75 }); } ok &= run("cube orbs", m, 5500, {}, 20000); }
    { LevelMap m; for (float x = 600; x < 7000; x += r(620, 760)) { // chains of orbs over long spike pits, some orbs are weaker
          int n = 1 + rng() % 3; float end = x + 100; for (int i = 0; i < n; i++) { bool weak = rng() % 3 == 0; float y = r(45, 75); Thing o{ Kind::Orb, end - 15, y, end + 15, y + 30 }; o.type = weak; m.add(o); end += weak ? 85 : 118; }
          for (float s = x; s < end - 25; s += 30) spike(m, s); }
      if (furthest(m, 8000, {}) < 0) ok &= run("orb chains", m, 8000, {}, 20000); }
    { LevelMap m; for (float x = 600; x < 7000; x += r(420, 560)) { m.add({ Kind::Pad, x, 0, x + 25, 4 }); for (float s = x + 60; s < x + 180; s += 30) spike(m, s); if (rng() % 2) spike(m, x + 290 + r(-20, 40)); }
      if (furthest(m, 7600, {}) < 0) ok &= run("jump pads", m, 7600, {}, 20000); }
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
    // Long levels where checkpoints load wrong: the run has to survive its check from 0%.
    { LevelMap m; for (float x = 600; x < 22000; x += r(170, 420)) { int n = 1 + rng() % 3; for (int i = 0; i < n; i++) spike(m, x + i * 30); }
      ok &= run("long cube, bad saves", m, 22500, {}, 40000, true); }
    { LevelMap m; corridor(m, 500, 9000, 75, 24); for (float x = 9400; x < 15000; x += r(170, 420)) { spike(m, x); if (rng() % 2) spike(m, x + 30); } corridor(m, 15500, 22000, 75, 24);
      ok &= run("long mixed, bad saves", m, 22500, { { 300, Mode::Ship }, { 9150, Mode::Cube }, { 15200, Mode::Ship } }, 40000, true); }
    { LevelMap m; corridor(m, 500, 16000, 46, 34); int const end = furthest(m, 16500, { { 300, Mode::Wave } }); if (end >= 0) std::printf("(long wave cannot be beaten past tick %d)\n", end); else ok &= run("long wave, bad saves", m, 16500, { { 300, Mode::Wave } }, 40000, true); }
    // Very wrong checkpoints, in wide wave and ship tunnels far into a long level.
    roughness = 7.f;
    { LevelMap m; corridor(m, 500, 13000, 80, 30); corridor(m, 13000, 16000, 48, 34); if (furthest(m, 16500, { { 300, Mode::Wave } }) < 0) ok &= run("wave, awful saves", m, 16500, { { 300, Mode::Wave } }, 40000, true); }
    { LevelMap m; corridor(m, 500, 10000, 110, 20); corridor(m, 10000, 13000, 76, 24); ok &= run("ship, awful saves", m, 13500, { { 300, Mode::Ship } }, 40000, true); }
    { LevelMap m; corridor(m, 500, 9000, 110, 20); for (float x = 9600; x < 13000; x += r(190, 420)) { int n = 1 + rng() % 3; for (int i = 0; i < n; i++) spike(m, x + i * 30); } // it has to guess at the end
      ok &= run("late robot, awful saves", m, 13500, { { 300, Mode::Ship }, { 9150, Mode::Robot } }, 40000, true); }
    roughness = 1.f;
    sideways = true; // like Stereo Madness in the real game: a fix that works from a checkpoint fails from 0%
    { LevelMap m; for (float x = 600; x < 22000; x += r(170, 420)) { int n = 1 + rng() % 3; for (int i = 0; i < n; i++) spike(m, x + i * 30); }
      if (furthest(m, 22500, {}) < 0) ok &= run("cube, shifted saves", m, 22500, {}, 40000, true); else std::puts("(cube, shifted saves cannot be beaten)"); }
    { LevelMap m; corridor(m, 500, 9000, 110, 20); for (float x = 9600; x < 13000; x += r(190, 420)) { int n = 1 + rng() % 3; for (int i = 0; i < n; i++) spike(m, x + i * 30); }
      ok &= run("robot, shifted saves", m, 13500, { { 300, Mode::Ship }, { 9150, Mode::Robot } }, 40000, true); }
    sideways = false;
    // Round saws and slopes: as plain boxes these would leave no way through.
    auto saw = [](LevelMap& m, float x, float y, float r) { Thing t{ Kind::Hazard, x - r, y - r, x + r, y + r }; t.radius = r; m.add(t); };
    for (Mode mode : { Mode::Wave, Mode::Ship }) {
        LevelMap m; float gap = mode == Mode::Wave ? 24 : 46, y = 150;
        for (float x = 600; x < 6000; x += 75) { y = std::clamp(y + r(-28, 28), 90.f, 210.f); saw(m, x, y - gap - 38, 38); saw(m, x + 37, y + gap + 38, 38); m.add({ Kind::Hazard, x - 38, 0, x + 38, y - gap - 40 }); m.add({ Kind::Hazard, x, y + gap + 40, x + 75, 300 }); }
        if (furthest(m, 6500, { { 300, mode } }) < 0) ok &= run(mode == Mode::Wave ? "saws, wave" : "saws, ship", m, 6500, { { 300, mode } }, 20000); }
    { LevelMap m; float y = 150; bool up = true;
      for (float x = 600; x < 6000; x += 60) { if (y > 200) up = false; if (y < 100) up = true; if (rng() % 4 == 0) up = !up; float to = std::clamp(y + (up ? 60.f : -60.f), 70.f, 230.f); if (std::abs(to - y) < 59) { up = !up; to = y + (up ? 60.f : -60.f); }
          float lo = std::min(y, to), hi = std::max(y, to); constexpr float G = 24;
          Thing f{ Kind::Solid, x, lo - G, x + 60, hi - G }; f.slope = 1; f.corners = 3; f.at = { { { x, y - G }, { x + 60, to - G }, { up ? x + 60 : x, lo - G } } }; m.add(f); m.add({ Kind::Solid, x, 0, x + 60, lo - G });
          Thing c{ Kind::Solid, x, lo + G, x + 60, hi + G }; c.slope = -1; c.corners = 3; c.at = { { { x, y + G }, { x + 60, to + G }, { up ? x : x + 60, hi + G } } }; m.add(c); m.add({ Kind::Solid, x, hi + G, x + 60, 300 });
          y = to; }
      if (furthest(m, 6500, { { 300, Mode::Wave } }) < 0) ok &= run("slopes, wave", m, 6500, { { 300, Mode::Wave } }, 20000); }
    // Hills to slide over, with spikes on and between them.
    auto hill = [](LevelMap& m, float x, float from, float to, float base = 0) {
        bool up = to > from; float lo = std::min(from, to), hi = std::max(from, to);
        Thing f{ Kind::Solid, x, base + lo, x + 60, base + hi }; f.slope = 1; f.corners = 3; f.at = { { { x, base + from }, { x + 60, base + to }, { up ? x + 60 : x, base + lo } } }; m.add(f);
        if (lo > 0) m.add({ Kind::Solid, x, base, x + 60, base + lo }); };
    for (Mode mode : { Mode::Cube, Mode::Ball, Mode::Ship }) {
        LevelMap m; for (float x = 600; x < 6000; x += r(520, 640)) {
            float h = rng() % 2 ? 60 : 30; hill(m, x, 0, h); m.add({ Kind::Solid, x + 60, 0, x + 180, h }); if (rng() % 2) m.add({ Kind::Hazard, x + 117, h + 6, x + 123, h + 18 }); hill(m, x + 180, h, 0);
            spike(m, x + 240 + r(60, 110)); if (mode != Mode::Cube) m.add({ Kind::Hazard, x + r(20, 160), h + 85, x + 230, 300 }); }
        if (furthest(m, 6500, { { 300, mode } }) < 0) ok &= run(mode == Mode::Cube ? "hills, cube" : mode == Mode::Ball ? "hills, ball" : "hills, ship", m, 6500, { { 300, mode } }, 20000); }
    { LevelMap m; bool flip = false; m.add({ Kind::Solid, 300, 240, 9000, 270 }); // gravity portals between two floors
      for (float x = 600; x < 6500; x += r(330, 520)) {
          int n = 1 + rng() % 2; for (int i = 0; i < n; i++) { float at = x + i * 30; m.add({ Kind::Hazard, at + 12, flip ? 222.f : 6.f, at + 18, flip ? 234.f : 18.f }); }
          if (rng() % 2) { flip = !flip; Thing p{ Kind::Portal, x + 170, 0, x + 200, 240 }; p.effect = flip ? Effect::FlipOn : Effect::FlipOff; m.add(p); m.add({ Kind::Hazard, x + 230 + r(0, 60), flip ? 0.f : 180.f, x + 320, flip ? 60.f : 240.f }); } }
      if (furthest(m, 7000, {}) < 0) ok &= run("gravity portals", m, 7000, {}, 20000); }
    // Forks: staying on the floor is safe for long, but only the portal up on the blocks leads on.
    { LevelMap m; for (float x = 700; x < 7000; x += 2000) {
          float up = r(0, 60); spike(m, x - 150); m.add({ Kind::Solid, x, 0, x + 60, 30 }); m.add({ Kind::Solid, x + 150 + up, 0, x + 210 + up, 60 }); m.add({ Kind::Solid, x + 310 + up, 60, x + 370 + up, 90 });
          Thing p{ Kind::Portal, x + 420 + up, 80, x + 450 + up, 170 }; p.effect = Effect::ToMode; p.toMode = Mode::Ship; m.add(p);
          float y = 130; for (float s = x + 1250; s < x + 1610; s += 60) { y = std::clamp(y + r(-14, 14), 70.f, 170.f); m.add({ Kind::Hazard, s, 0, s + 60, y }); m.add({ Kind::Hazard, s, y + 85, s + 60, 1000 }); }
          Thing c{ Kind::Portal, x + 1640, 0, x + 1670, 300 }; c.effect = Effect::ToMode; c.toMode = Mode::Cube; m.add(c); }
      if (furthest(m, 8500, {}) < 0) ok &= run("forks", m, 8500, {}, 20000); else std::puts("(forks cannot be beaten)"); }
    auto spikes = [&](LevelMap& m, int most) { for (float x = 600; x < 6000; x += r(190, 420)) { int n = 1 + rng() % most; for (int i = 0; i < n; i++) spike(m, x + i * 30); } };
    { LevelMap m; spikes(m, 3); // the low ceilings only fit a short robot jump
      for (float x = 6300; x < 8000; x += 420) { spike(m, x); m.add({ Kind::Hazard, x - 60, 95, x + 90, 300 }); }
      ok &= run("robot", m, 8500, { { 300, Mode::Robot } }, 20000); }
    { LevelMap m; for (float x = 700; x < 7000; x += r(90, 260)) spike(m, x, rng() % 2 ? 0 : 276); ok &= run("spider", m, 7500, { { 300, Mode::Spider } }, 20000); }
    { LevelMap m; for (float x = 600; x < 6000; x += r(200, 420)) { spike(m, x); if (rng() % 2) spike(m, x + 30); spike(m, x + r(-25, 45), 276); }
      if (furthest(m, 6500, {}, true) < 0) ok &= run("dual cube", m, 6500, {}, 20000, false, 0, true); }
    { LevelMap m; for (float x = 600; x < 6000; x += r(150, 260)) { float h = r(20, 85); m.add({ Kind::Hazard, x, 0, x + 30, h }); m.add({ Kind::Hazard, x, 300 - r(20, 85), x + 30, 300 }); if (rng() % 2) m.add({ Kind::Hazard, x, 140, x + 30, 160 }); }
      ok &= run("dual ship", m, 6500, { { 300, Mode::Ship } }, 20000, false, 0, true); }
    for (Mode mode : { Mode::Ship, Mode::Wave, Mode::Ufo }) {
        LevelMap m; m.add({ Kind::Pad, 6400, 0, 6430, 5 }); std::vector<Mover> movers;
        float gap = mode == Mode::Wave ? 60 : mode == Mode::Ship ? 90 : 110;
        for (float x = 600; x < 6000; x += r(170, 260)) {
            float y = r(80, 220 - gap), size = r(20, 60), speed = r(.01f, .03f), phase = r(0, 6);
            movers.push_back({ { Kind::Hazard, x, -300, x + 30, y }, size, speed, phase });
            movers.push_back({ { Kind::Hazard, x, y + gap, x + 30, 600 }, size, speed, phase });
        }
        ok &= run(mode == Mode::Ship ? "moving, ship" : mode == Mode::Wave ? "moving, wave" : "moving, ufo", m, 6500, { { 300, mode } }, 20000, false, 0, false, movers, live);
    }
    return ok ? 0 : 1;
}
