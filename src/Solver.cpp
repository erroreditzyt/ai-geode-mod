#include "Solver.hpp"

#include <cstdio>
#include <iterator>
#include <map>

namespace bot {

namespace {
    constexpr int CHECKPOINT_GAP = 90;
    constexpr int TRIES_PER_STAGE = 130;
    // How far before the death to change things, in ticks (240 = one second).
    constexpr int BACKOFF[] = { 60, 120, 220, 380, 620, 1000, 1600, 2600 };
    constexpr size_t MAX_SPOTS = 60000;
    constexpr int STEP_BACK = 50; // how far to go back when it looks hopeless
    constexpr int PROVE_EVERY = 1500; // start from 0% again after this much progress
    constexpr int STAGES = static_cast<int>(std::size(BACKOFF));

    // 0..127 with the order spread out: 0, 64, 32, 96, 16 ... so the whole
    // window is covered roughly first and then down to single ticks.
    int spreadOut(int i) {
        int out = 0;
        for (int bit = 0; bit < 7; bit++) out |= ((i >> bit) & 1) << (6 - bit);
        return out;
    }
}

void Solver::begin(LevelMap map, uint32_t seed) {
    *this = Solver();
    m_map = std::move(map);
    m_rng.seed(seed);
}

int Solver::heldFor(int tick) const {
    int const last = std::min(tick, static_cast<int>(m_current.size())) - 1;
    if (last < 0) return 1000;
    int n = 0;
    while (n < 60 && last - n >= 0 && m_current[last - n] == m_current[last]) n++;
    return n;
}

int Solver::backoff() const {
    int const usual = BACKOFF[std::min(m_stage, STAGES - 1)];
    // Go back to before the point of no return.
    return m_hopeless == NEVER ? usual : std::max(usual, std::min(m_bestDeath - m_hopeless + STEP_BACK, BACKOFF[STAGES - 1]));
}

void Solver::dropCheckpointsAfter(int tick) {
    while (!m_checkpoints.empty() && m_checkpoints.back() > tick) m_checkpoints.pop_back();
}

void Solver::startTry() {
    m_tries++;
    m_startTick = baseTick();
    m_fromStart = m_startTick == 0;
    if (m_fromStart && m_trueTries > 0) m_trueTries--;
    if (m_distrust && m_proven > m_distrustAt + 1500) m_distrust = false; // give them another chance
    m_onBest = true;
    m_drifted = false;
    m_nextGate = -1;
    m_lost = -1;
    m_current.assign(m_best.begin(), m_best.begin() + std::min<size_t>(baseTick(), m_best.size()));
    m_currentModes.assign(m_bestModes.begin(), m_bestModes.begin() + std::min<size_t>(baseTick(), m_bestModes.size()));
    m_holdUntil = m_waitUntil = 0;
    m_targetTick = -1000;
    m_reactedX = -1e9f;
    m_movingTick = -1000;
    m_currentPath.assign(m_bestPath.begin(), m_bestPath.begin() + std::min<size_t>(baseTick(), m_bestPath.size()));
    m_currentX.assign(m_bestX.begin(), m_bestX.begin() + std::min<size_t>(baseTick(), m_bestX.size()));
    m_idea.clear();
    m_expected.clear();
    m_views.clear();
    m_ideaUntil = 0;
    m_firstIdea = -1;
    m_planner.newTry();

    Plan p;
    p.think = true;
    p.style.horizon = chance(.2f) ? whole(200, 330) : whole(70, 170); // now and then, look much further
    p.style.step = whole(2, 6);
    // Calm first. The longer it is stuck, the more often it may click as fast as it wants.
    p.gap = p.style.gap = chance(m_stage == 0 ? (m_stageTries < 40 ? 1.f : .8f) : .6f) ? m_calm : 1;
    p.style.fewClicks = m_calm > 1;
    p.style.margin = real(0.f, 9.f);
    p.style.noise = real(0.f, 1.f);
    int const base = baseTick();
    if (m_bestDeath <= base) {
        p.pivot = base;
        p.look = 90.f;
        m_plan = p;
        return;
    }

    if (m_doubts > 0) {
        // It died too early last time. Play it again without changing anything.
        p.pivot = std::max(base, m_bestDeath - 1);
        m_plan = p;
        return;
    }

    moveSpotBase();
    int const window = std::min(BACKOFF[std::min(m_stage, STAGES - 1)], m_bestDeath - base);
    int const at = std::clamp(m_bestDeath - 1, 0, static_cast<int>(m_bestModes.size()) - 1);
    bool const flying = isFlying(m_bestModes[at]);
    int const n = m_stageTries;

    p.think = chance(.6f);
    p.look = real(20.f, 210.f);
    p.lead = real(3.f, 45.f);
    p.bias = chance(.4f) ? 0.f : real(-1.f, 1.f);
    p.oddGap = chance(.25f);
    p.lateHops = chance(.7f);
    p.watchSecond = chance(.5f);
    p.foresee = chance(.7f) ? 1.f : real(0.f, 1.f);
    m_hopMargin = real(0.f, 25.f);
    p.reactAt = real(8.f, 75.f);
    p.meanWait = whole(6, 110);
    p.meanHold = chance(.6f) ? whole(2, 14) : whole(15, 80);

    int const spot = m_stage >= 1 && chance(m_trueTries > 0 ? .4f : .95f) ? pickSpot() : -1;
    if (spot >= 0) {
        auto& from = m_spots[spot];
        from.visits++;
        auto& run = m_runs[from.run];
        m_script.assign(m_best.begin(), m_best.begin() + m_spotBase);
        m_script.insert(m_script.end(), run.begin(), run.begin() + (from.tick - m_spotBase));
        p.spot = spot;
        p.pivot = from.tick;
        float g = real(0.f, 1.f);
        p.ground = g < .3f ? Ground::React : g < .9f ? Ground::Random : g < .95f ? Ground::Hold : Ground::Idle;
        p.fly = chance(.5f) ? Fly::Steer : Fly::Random;
        m_plan = p;
        return;
    }

    // The run was longer once: change something here, then get back onto it.
    if (!m_guide.empty() && chance(.7f)) {
        p.pivot = std::max(base, m_bestDeath - 1 - static_cast<int>(real(0.f, 1.f) * static_cast<float>(window)));
        p.rejoin = p.pivot + (chance(.3f) ? 0 : whole(1, 150));
        p.shift = chance(.35f) ? 0 : chance(.7f) ? whole(-3, 3) : whole(-8, 8);
        p.trace = chance(.75f);
        p.ground = chance(.5f) ? Ground::React : Ground::Random;
        m_plan = p;
        return;
    }

    bool const sweep = !p.think && m_stage < 2 && (flying ? n % 3 == 2 : n < 128 && n % 4 != 3);
    if (sweep) {
        // One tap, tried at every moment before the death.
        int offset = 1 + spreadOut((flying ? n / 3 : n - n / 4) & 127) * std::max(window, 1) / 128;
        p.pivot = m_bestDeath - offset;
        p.tapEnd = p.pivot + (flying ? whole(1, 40) : (m_stage == 0 && n % 2 ? 5 : whole(3, 70)));
        p.simpleUntil = m_bestDeath + 25;
    } else {
        p.pivot = m_bestDeath - 1 - static_cast<int>(real(0.f, 1.f) * window);
        if (p.think && m_hopeless != NEVER && chance(.8f)) p.pivot = m_hopeless - whole(1, STEP_BACK);
        float g = real(0.f, 1.f);
        p.ground = g < .4f ? Ground::React : g < .85f ? Ground::Random : g < .93f ? Ground::Hold : Ground::Idle;
        float f = real(0.f, 1.f);
        p.fly = f < .8f ? Fly::Steer : f < .94f ? Fly::Random : f < .97f ? Fly::Hold : Fly::Idle;
    }
    if (p.ground == Ground::Idle && chance(.5f)) p.ground = Ground::React;
    p.pivot = std::clamp(p.pivot, base, m_bestDeath - 1);
    if (!sweep && !p.think && chance(.4f)) {
        p.nudged = true;
        p.pivot = nudgeClicks(p.pivot);
    }
    m_plan = p;
}

// Copies the best run and moves its clicks after `from` by a few ticks each,
// sometimes removing or adding one. Returns the first tick that changed.
int Solver::nudgeClicks(int from) {
    int const end = std::min(m_bestDeath, static_cast<int>(m_best.size()));
    m_script.assign(m_best.begin(), m_best.begin() + end);
    // Do not cut a hold in half: move on to the next released tick.
    while (from < end && m_best[from]) from++;
    std::fill(m_script.begin() + std::min(from, end), m_script.end(), uint8_t(0));

    int const amount = whole(1, 24);
    int free = from;
    auto press = [&](int start, int length) {
        start = std::max(start, free);
        int stop = std::min(start + std::max(length, 1), end);
        for (int i = start; i < stop; i++) m_script[i] = 1;
        free = stop + 1;
    };
    for (int i = from; i < end;) {
        if (!m_best[i]) { i++; continue; }
        int stop = i;
        while (stop < end && m_best[stop]) stop++;
        if (!chance(.07f)) press(i + whole(-amount, amount), stop - i + (chance(.3f) ? whole(-amount, amount) : 0));
        if (chance(.07f)) press(stop + whole(3, 60), whole(1, 12));
        i = stop;
    }
    for (int i = from; i < end; i++) if (m_script[i] != m_best[i]) return i;
    return std::min(from, m_bestDeath - 1);
}

bool Solver::wantsCheckpoint(int tick) const {
    if (!usesCheckpoints()) return false;
    if (tick < 5 || m_lost >= 0 || tick - baseTick() < CHECKPOINT_GAP) return false;
    // Only while released, so loading it can never disagree about a held button.
    if (static_cast<int>(m_current.size()) != tick) return false;
    for (int i = tick - 3; i < tick; i++) if (m_current[i]) return false;
    for (int bad : m_badCheckpoints) if (std::abs(bad - tick) < 12) return false;
    if (tick > m_bestDeath) return true;
    // On the way back from 0% only a few far ones are needed.
    if (tick < m_bestDeath - BACKOFF[4] && tick - baseTick() < CHECKPOINT_GAP * 4) return false;
    return m_onBest && !m_drifted && tick <= m_bestDeath - backoff();
}

void Solver::tap(int tick, int length) {
    m_holdUntil = tick + length;
    m_waitUntil = m_holdUntil + 2;
}

void Solver::randomClicks(int tick) {
    if (tick < m_waitUntil) return;
    if (chance(1.f / m_plan.meanWait)) tap(tick, 1 + whole(0, m_plan.meanHold * 2));
}

// Refreshes the list of moving objects every few ticks.
void Solver::lookAround(View const& v) {
    if (v.tick - m_movingTick < 6 && v.tick >= m_movingTick) return;
    m_movingTick = v.tick;
    m_moving.clear();
    m_lookup(v, m_moving);
}

// Calls func for everything in this slice of the level. Moving objects are given
// where they should be by the time the player gets there.
template <class Func>
void Solver::forEachIn(View const& v, float fromX, float toX, Func&& func) {
    m_map.forEachIn(fromX, toX, func);
    if (!m_lookup) return;
    lookAround(v);
    float const speed = std::max(std::abs(v.dx), .1f);
    int const age = v.tick - m_movingTick;
    for (auto t : m_moving) {
        float const x = std::clamp(v.x, t.minX, t.maxX);
        float const ticks = (std::min(std::abs(x - v.x) / speed, 240.f)) * m_plan.foresee + static_cast<float>(age);
        t.shift(t.vx * ticks, t.vy * ticks);
        if (t.maxX >= fromX && t.minX <= toX) func(t);
    }
}

// On the ground: click when a hazard or orb is a chosen distance ahead.
bool Solver::react(View const& v) {
    if (v.tick >= m_waitUntil) {
        float dir = v.dx < 0.f ? -1.f : 1.f;
        float edge = v.x + dir * 85.f;
        forEachIn(v, std::min(v.x, edge), std::max(v.x, edge), [&](Thing const& t) {
            if (v.tick < m_waitUntil || t.kind == Kind::Pad || t.kind == Kind::Portal) return;
            float ahead = (t.midX() - v.x) * dir;
            float side = v.mode == Mode::Ball || v.mode == Mode::Spider ? 60.f : 38.f;
            if (std::abs(t.midY() - v.y) > side) return;
            // Solids only matter when they are a wall, not the floor being stood on.
            if (t.kind == Kind::Solid && (t.maxY <= v.y - 10.f || t.minY >= v.y + 10.f)) return;
            float at = t.kind == Kind::Orb ? m_plan.reactAt * .4f : m_plan.reactAt;
            if (ahead < 0.f || ahead > at || std::abs(t.midX() - m_reactedX) < 12.f) return;
            m_reactedX = t.midX();
            if (chance(.85f)) tap(v.tick, 1 + whole(1, m_plan.meanHold));
        });
    }
    return v.tick < m_holdUntil;
}

// In the air: aim for the middle of an open gap ahead.
bool Solver::steer(View const& v) {
    float const need = v.mini ? 14.f : 26.f;
    if (v.tick - m_targetTick >= 6) {
        m_targetTick = v.tick;
        float at = v.x + (v.dx < 0.f ? -m_plan.look : m_plan.look);
        std::vector<Gap> walls;
        forEachIn(v, at - 10.f, at + 10.f, [&](Thing const& t) {
            if (t.kind == Kind::Solid || t.kind == Kind::Hazard) { auto [low, high] = t.span(at - 10.f, at + 10.f); walls.push_back({ low, high }); }
        });
        auto gaps = LevelMap::openGaps(std::move(walls), v.floorY, v.ceilY);
        std::erase_if(gaps, [&](Gap const& g) { return g.size() < need; });
        if (!gaps.empty()) {
            Gap pick = gaps[0];
            if (m_plan.oddGap) {
                pick = gaps[static_cast<size_t>(m_plan.pivot) % gaps.size()];
            } else {
                auto distance = [&](Gap const& g) { return v.y < g.low ? g.low - v.y : v.y > g.high ? v.y - g.high : 0.f; };
                for (auto& g : gaps) if (distance(g) < distance(pick)) pick = g;
            }
            m_target = pick.mid() + m_plan.bias * std::max(0.f, pick.size() / 2.f - need / 2.f);
        } else {
            m_target = v.y;
        }
    }
    bool const up = m_target - v.y - m_plan.lead * v.dy > 0.f;
    switch (v.mode) {
        case Mode::Ufo:
            if (m_plan.lateHops) {
                // Fall until something is close below (or above, upside down), then hop.
                float const flip = v.upsideDown ? -1.f : 1.f;
                float const size = need / 2.f + 2.f;
                float const from = v.x - 15.f, to = v.x + 15.f + m_plan.look * .4f;
                float base = v.upsideDown ? -v.ceilY : v.floorY;
                forEachIn(v, std::min(from, to), std::max(from, to), [&](Thing const& t) {
                    if (t.kind != Kind::Solid && t.kind != Kind::Hazard) return;
                    if (t.midY() * flip < v.y * flip) base = std::max(base, v.upsideDown ? -t.minY : t.maxY);
                });
                if (v.tick >= m_waitUntil && v.y * flip + v.dy * flip * 4.f < base + size + m_hopMargin) {
                    tap(v.tick, 2);
                    m_waitUntil += 12;
                    m_hopMargin = real(0.f, 25.f);
                }
                return v.tick < m_holdUntil;
            }
            if (v.tick >= m_waitUntil && up != v.upsideDown) tap(v.tick, 2);
            return v.tick < m_holdUntil;
        case Mode::Swing: // a click swaps which way it falls
            if (v.tick >= m_waitUntil && up != v.upsideDown) { tap(v.tick, 2); m_waitUntil += 4; }
            return v.tick < m_holdUntil;
        default:
            return up != v.upsideDown;
    }
}

// Flying past a gamemode portal means it is somewhere it should not be, however
// long it lives there.
void Solver::checkRoute(View const& v) {
    auto& gates = m_map.gates();
    if (m_nextGate < 0) {
        m_nextGate = 0;
        while (m_nextGate < static_cast<int>(gates.size()) && gates[m_nextGate].maxX + 16.f < v.x) m_nextGate++;
    }
    if (m_nextGate >= static_cast<int>(gates.size()) || v.dx <= 0.f || v.x < gates[m_nextGate].maxX + 16.f) return;
    int const gate = m_nextGate++;
    bool const ignored = gate < static_cast<int>(m_gateOff.size()) && m_gateOff[gate];
    if (ignored || v.mode == gates[gate].mode || (v.dual && v.mode2 == gates[gate].mode) || m_lost >= 0) return;
    m_lost = v.tick;
    if (m_lostGate != gate) { m_lostGate = gate; m_lostTries = 0; }
}

// Still alive while touching something that should have killed it? Then it is
// smaller than it looks (or harmless), and the planner should know.
void Solver::trustGame(View const& v) {
    for (int i = 0; i < (v.dual ? 2 : 1); i++) {
        bool const mini = i ? v.mini2 : v.mini, wave = (i ? v.mode2 : v.mode) == Mode::Wave;
        float const size = (mini ? 9.f : 15.f) / (wave ? 3.f : 1.f), y = i ? v.y2 : v.y;
        m_map.change(v.x - 15.f, v.x + 15.f, [&](Thing& t) {
            if (t.kind != Kind::Hazard && !(wave && t.kind == Kind::Solid)) return;
            if (!t.hits(v.x, y, size - .3f, size - .3f)) return;
            while (t.trim < 16.f && t.hits(v.x, y, size, size)) t.trim += .5f;
            m_corrected++;
            m_hopeless = NEVER; // look at it again with this in mind
        });
    }
}

// Lets the planner learn from what just happened, and tells it about orbs and pads.
void Solver::watch(View const& v, bool lastHold) {
    Thing found[2];
    Thing const* touching[2] = {};
    Thing slope[2];
    Thing const* slopes[2] = {};
    auto look = [&](Thing const& t) {
        if (t.slope) for (int i = 0; i < (v.dual ? 2 : 1); i++) {
            if (!Planner::standsOn(t, i ? v.second() : v)) continue;
            // At the seam of two slopes, take the one under the player's middle.
            if (slopes[i] && (v.x < t.minX || v.x > t.maxX)) continue;
            slope[i] = t;
            slopes[i] = &slope[i];
        }
        if (t.kind != Kind::Orb && t.kind != Kind::Pad) return;
        for (int i = 0; i < (v.dual ? 2 : 1); i++) {
            float const size = (i ? v.mini2 : v.mini) ? 9.f : 15.f, y = i ? v.y2 : v.y;
            if (t.maxX < v.x - size || t.minX > v.x + size || t.maxY < y - size || t.minY > y + size) continue;
            found[i] = t;
            touching[i] = &found[i];
        }
    };
    trustGame(v);
    checkRoute(v);
    m_map.forEachIn(v.x - 15.f, v.x + 15.f, look);
    if (m_lookup) for (auto& t : m_moving) look(t);
    m_planner.watch(v, lastHold, touching, slopes);
}

bool Solver::decide(View const& real) {
    int const t = real.tick;
    bool guessed = false;
    watch(real, t > 0 && t <= static_cast<int>(m_current.size()) && m_current[t - 1]);
    View const v = real.dual && m_plan.watchSecond ? real.second() : real;
    if (m_stage >= 1 && t % 8 == 0 && t > baseTick() && t >= m_plan.pivot) remember(real);
    bool hold = false;
    if (m_plan.spot >= 0 && t < m_plan.pivot) {
        hold = m_script[t];
    } else if (t < m_plan.pivot && t < static_cast<int>(m_best.size())) {
        hold = m_best[t];
    } else if (m_plan.nudged && t < static_cast<int>(m_script.size())) {
        hold = m_script[t];
    } else if (followGuide(real, hold) || think(real, hold)) {
    } else if (t < m_plan.tapEnd) {
        hold = true;
    } else if (t < m_plan.simpleUntil) {
        hold = false;
    } else if (isFlying(v.mode)) {
        guessed = true;
        switch (m_plan.fly) {
            case Fly::Steer: hold = steer(v); break;
            case Fly::Random: randomClicks(t); hold = t < m_holdUntil; break;
            case Fly::Hold: hold = true; break;
            case Fly::Idle: break;
        }
    } else {
        switch (m_plan.ground) {
            case Ground::React: hold = react(v); break;
            case Ground::Random: randomClicks(t); hold = t < m_holdUntil; break;
            case Ground::Hold: hold = true; break;
            case Ground::Idle: break;
        }
    }
    if (guessed && m_plan.gap > 1 && t > 0 && t <= static_cast<int>(m_current.size()) && hold != (m_current[t - 1] != 0) && heldFor(t) < m_plan.gap) hold = !hold;
    if (m_onBest) {
        if (t < static_cast<int>(m_bestPath.size())) {
            // A start from 0% shows the real path. Only a checkpoint can be off.
            if (m_fromStart) {
                m_bestPath[t] = real.y;
                m_bestX[t] = real.x;
            } else if (m_bestPath[t] != NOWHERE) {
                float const off = std::max(std::abs(m_bestPath[t] - real.y), std::abs(m_bestX[t] - real.x) * 2.f);
                m_worstDrift = std::max(m_worstDrift, std::min(off, 99.f));
                if (off > 1.f) m_drifted = true;
            }
        }
        if (t >= static_cast<int>(m_best.size()) || (m_best[t] != 0) != hold) m_onBest = false;
    }
    m_current.resize(t + 1, 0);
    m_currentModes.resize(t + 1, v.mode);
    m_current[t] = hold;
    if (m_views.size() >= 480) m_views.erase(m_views.begin(), m_views.begin() + 240);
    m_views.push_back(real);
    m_currentPath.resize(t + 1, NOWHERE);
    m_currentPath[t] = real.y;
    m_currentX.resize(t + 1, NOWHERE);
    m_currentX[t] = real.x;
    m_currentModes[t] = v.mode;
    return hold;
}

// Files the current situation if nothing like it was seen at this moment before.
void Solver::remember(View const& v) {
    if (m_spots.size() >= MAX_SPOTS || v.tick < m_bestDeath - backoff()) return;
    auto part = [](float value, float size) { return static_cast<uint64_t>(static_cast<int64_t>(std::floor(value / size)) & 0xFFFF); };
    uint64_t key = static_cast<uint64_t>(v.tick / 8) & 0xFFFFF;
    key = key << 14 | (part(v.y, 8.f) & 0x3FFF);
    key = key << 10 | (part(v.dy, .3f) & 0x3FF);
    key = key << 3 | static_cast<uint64_t>(v.mode);
    key = key << 1 | static_cast<uint64_t>(v.upsideDown);
    key = key << 1 | static_cast<uint64_t>(!m_current.empty() && m_current.back());
    if (v.dual) {
        // Mix in player 2, so the same height with a different partner counts as new.
        uint64_t other = part(v.y2, 8.f) << 32 | part(v.dy2, .3f) << 8 | static_cast<uint64_t>(v.mode2) << 1 | static_cast<uint64_t>(v.upsideDown2);
        key ^= (other + 1) * 0x9E3779B97F4A7C15ull;
    }
    if (m_spotIndex.emplace(key, static_cast<int>(m_spots.size())).second) {
        // The clicks are added to m_runs when this try ends.
        m_spots.push_back({ v.tick, static_cast<int>(m_runs.size()), 0 });
        m_foundSpot = true;
    }
}

// Prefers spots close to the hard part that were not used much yet.
int Solver::pickSpot() {
    if (m_spots.empty()) return -1;
    int best = -1;
    float bestScore = 0.f;
    float const distance = real(0.f, 1.f) * 6.f / static_cast<float>(backoff());
    for (int i = 0; i < 24; i++) {
        int const at = whole(0, static_cast<int>(m_spots.size()) - 1);
        auto& spot = m_spots[at];
        if (spot.tick <= baseTick()) continue;
        float score = static_cast<float>(spot.visits) + static_cast<float>(std::max(0, m_bestDeath - spot.tick)) * distance;
        if (best < 0 || score < bestScore) {
            best = at;
            bestScore = score;
        }
    }
    return best;
}

void Solver::forgetSpots() {
    m_spots.clear();
    m_spotIndex.clear();
    m_runs.clear();
    m_spotBase = baseTick();
    m_foundSpot = false;
}

// Tries start at the newest checkpoint. Keep the remembered spots in line with it.
void Solver::moveSpotBase() {
    int const base = baseTick();
    if (base == m_spotBase) return;
    if (base > m_spotBase) {
        // Spots on other paths cannot be reached from here any more. Keep the rest.
        int const cut = base - m_spotBase;
        std::vector<int> moved(m_runs.size(), -1);
        std::vector<std::vector<uint8_t>> runs;
        for (size_t i = 0; i < m_runs.size(); i++) {
            auto& run = m_runs[i];
            if (static_cast<int>(run.size()) <= cut || !std::equal(run.begin(), run.begin() + cut, m_best.begin() + m_spotBase)) continue;
            moved[i] = static_cast<int>(runs.size());
            runs.emplace_back(run.begin() + cut, run.end());
        }
        std::vector<Spot> spots;
        std::vector<int> index(m_spots.size(), -1);
        for (size_t i = 0; i < m_spots.size(); i++) {
            auto spot = m_spots[i];
            if (spot.tick <= base || moved[spot.run] < 0) continue;
            spot.run = moved[spot.run];
            index[i] = static_cast<int>(spots.size());
            spots.push_back(spot);
        }
        for (auto it = m_spotIndex.begin(); it != m_spotIndex.end();) {
            it->second = index[it->second];
            it = it->second < 0 ? m_spotIndex.erase(it) : std::next(it);
        }
        m_spots = std::move(spots);
        m_runs = std::move(runs);
        m_spotBase = base;
        return;
    }
    for (auto& run : m_runs) run.insert(run.begin(), m_best.begin() + base, m_best.begin() + m_spotBase);
    m_spotBase = base;
}

// Gets ready to fix the best run at this tick. What came after is kept as a guide.
void Solver::repair(int tick) {
    if (static_cast<int>(m_best.size()) > tick + 10) {
        // Keep the newest way past this spot, and what came after it in a longer old run.
        auto put = [](auto& guide, auto const& best) {
            if (guide.size() > best.size()) std::copy(best.begin(), best.end(), guide.begin());
            else guide = best;
        };
        put(m_guide, m_best);
        put(m_guidePath, m_bestPath);
    }
    m_sameSpot = std::abs(tick - m_repairedAt) < 150 ? m_sameSpot + 1 : 0;
    m_repairedAt = tick;
    m_trueTries = 40 * (1 + std::min(m_sameSpot, 6));
    if (m_sameSpot >= 2) {
        m_distrust = true;
        m_distrustAt = tick;
    }
    if (m_bestDeath >= m_wall) {
        m_wall = m_bestDeath;
        m_wallStage = std::max(m_wallStage, m_stage);
    }
    m_checkpoints.clear();
    m_best.resize(std::min<size_t>(m_best.size(), tick + 1));
    m_bestModes.resize(m_best.size(), Mode::Cube);
    m_bestPath.resize(m_best.size(), NOWHERE);
    m_bestX.resize(m_best.size(), NOWHERE);
    m_bestDeath = m_record = tick;
    m_hopeless = NEVER;
    m_proven = tick;
    // The same spot again: the mistake is further back than it looked last time.
    m_stage = std::min(m_sameSpot, STAGES - 2);
    m_stageTries = 0;
    if (m_stage) m_hardUntil = tick + 300;
    m_repairs++;
    forgetSpots();
}

// Back on the old run: same clicks, or the same heights while flying.
bool Solver::followGuide(View const& v, bool& hold) {
    if (v.tick < m_plan.rejoin) return false;
    int const at = v.tick - m_plan.shift;
    if (at < 0 || at >= static_cast<int>(m_guide.size())) return false;
    hold = m_guide[at];
    if (m_plan.trace && (v.mode == Mode::Ship || v.mode == Mode::Wave)) {
        int const ahead = v.mode == Mode::Wave ? 2 : 8;
        int const to = std::min(v.tick + ahead, static_cast<int>(m_guidePath.size()) - 1);
        if (to > v.tick && m_guidePath[to] != NOWHERE) {
            float const off = m_guidePath[to] - v.y - (v.mode == Mode::Ship ? v.dy * static_cast<float>(to - v.tick) : 0.f);
            // Right on it: the old clicks are best.
            if (std::abs(off) > (v.mode == Mode::Wave ? std::abs(v.dx) * 2.f + .5f : .15f)) hold = (off > 0.f) != v.upsideDown;
        }
    }
    return true;
}

// Clicks what the planner came up with, and asks it again every few ticks.
bool Solver::think(View const& v, bool& hold) {
    if (!m_plan.think) return false;
    m_thinking = m_planner.knows(v);
    if (!m_thinking) return false;
    int at = v.tick - m_ideaTick;
    // How good was the last guess?
    if (at >= 1 && at <= static_cast<int>(m_expected.size()) && m_expected[at - 1] != NOWHERE) {
        m_guesses = std::min(m_guesses + 1, 500);
        m_missed += (std::min(std::abs(m_expected[at - 1] - v.y), 60.f) - m_missed) / static_cast<float>(m_guesses);
    }
    if (v.tick >= m_ideaUntil || at >= static_cast<int>(m_idea.size())) {
        std::vector<Thing> around;
        float const reach = v.dx * static_cast<float>(m_plan.style.horizon);
        float const from = std::min(v.x, v.x + reach) - 40.f, to = std::max(v.x, v.x + reach) + 40.f;
        m_map.forEachIn(from, to, [&](Thing const& t) {
            if (around.empty() || around.back().minX != t.minX || around.back().minY != t.minY) around.push_back(t);
        });
        if (m_lookup) {
            lookAround(v);
            float const age = static_cast<float>(v.tick - m_movingTick);
            for (auto t : m_moving) { // where it is now; the planner moves it along
                t.shift(t.vx * age, t.vy * age);
                t.vx *= m_plan.foresee; t.vy *= m_plan.foresee;
                if (t.maxX >= from - 60.f && t.minX <= to + 60.f) around.push_back(t);
            }
        }
        bool const last = !m_current.empty() && m_current.back();
        int const held = heldFor(v.tick);
        bool off = false, otherOff = false; // does it miss a portal it has to take?
        int lived = m_planner.plan(v, last, held, around, m_plan.style, m_rng, m_idea, &m_expected, &off);
        auto whole = [](int ticks, Planner::Style const& style) { return ticks >= style.horizon / std::max(style.step, 1) * style.step - style.step; };
        bool through = whole(lived, m_plan.style) || (!isFlying(v.mode) && lived >= m_plan.style.horizon - 2);
        through = through && !off;
        if (!through) {
            // Too careful to fit through? Look again with no room to spare.
            auto tight = m_plan.style;
            tight.margin = 0.f;
            tight.fine = true;
            tight.step = chance(.5f) ? 1 : std::max(1, tight.step / 2);
            std::vector<uint8_t> other;
            std::vector<float> otherWay;
            int more = m_planner.plan(v, last, held, around, tight, m_rng, other, &otherWay, &otherOff);
            bool fits = whole(more, tight) && !otherOff;
            if (!fits && tight.gap > 1) {
                // Still no way: click a bit faster, then as fast as it takes.
                for (int gap : { (tight.gap * 2 + 2) / 3, (tight.gap + 2) / 3, 2, 1 }) {
                    if (gap == 1 && m_stage == 0 && m_stageTries < 12) break;
                    if (gap >= tight.gap) continue;
                    tight.gap = gap;
                    std::vector<uint8_t> faster;
                    std::vector<float> fasterWay;
                    int const reach2 = m_planner.plan(v, last, held, around, tight, m_rng, faster, &fasterWay, &otherOff);
                    if (reach2 < more || (reach2 == more && otherOff)) continue;
                    more = reach2;
                    other = std::move(faster);
                    otherWay = std::move(fasterWay);
                    if ((fits = whole(more, tight) && !otherOff)) break;
                }
            }
            if (more > lived || fits) {
                through = through || fits;
                lived = more;
                m_idea = std::move(other);
                m_expected = std::move(otherWay);
            }
        }
        m_ideaTick = v.tick;
        if (m_firstIdea < 0) {
            m_firstIdea = through;
            m_firstDeath = v.tick + lived;
        }
        // No way out even after a close look: play it to the end instead of thinking about it at every tick.
        m_ideaUntil = v.tick + (!through ? std::max(4, lived - 4) : std::clamp(lived / 3, 1, isFlying(v.mode) ? 12 : 24));
        if (lived == 0) { m_ideaUntil = v.tick + 4; return false; }
        at = 0;
    }
    hold = m_idea[at];
    return true;
}

// Forgets the spots this try found after it left the route.
void Solver::dropSpotsAfter(int tick) {
    int const run = static_cast<int>(m_runs.size());
    while (!m_spots.empty() && m_spots.back().run == run && m_spots.back().tick > tick) {
        int const last = static_cast<int>(m_spots.size()) - 1;
        std::erase_if(m_spotIndex, [&](auto const& entry) { return entry.second == last; });
        m_spots.pop_back();
    }
}

// The checkpoint this try began at is no good, but an older one may well be.
void Solver::dropBadCheckpoint() {
    m_wrongStarts++;
    if (m_badCheckpoints.size() > 40) m_badCheckpoints.clear();
    m_badCheckpoints.push_back(m_startTick);
    dropCheckpointsAfter(m_startTick - 1);
    // Several in a row: then the run itself may be wrong. Only a start from 0% can tell.
    if (m_wrongStarts % 12 == 0) {
        m_distrust = true;
        m_distrustAt = m_bestDeath;
    }
    if (++m_wrongInRow >= 3) {
        m_wrongInRow = 0;
        m_checkpoints.clear();
    }
}

void Solver::countFailure() {
    // If it can tell that there is no way out from there, it goes back further sooner.
    if ((m_stageTries += m_firstIdea == 0 ? 6 : 1) < (m_stage == 0 ? TRIES_PER_STAGE : TRIES_PER_STAGE * 3)) return;
    m_stageTries = 0;
    if (m_stage == 0) m_hardUntil = m_bestDeath + 600;
    m_stage++;
    if (m_stage >= STAGES) {
        m_stage = 1;
        m_hopeless = NEVER; // it may have been wrong about that
        forgetSpots();
    }
    dropCheckpointsAfter(m_bestDeath - backoff());
}

void Solver::onDeath(int tick) {
    if (!m_views.empty()) {
        auto& last = m_views.back();
        Death const death{ tick, last.x, last.y, last.mode, m_plan.think };
        if (m_deaths.size() < 300) m_deaths.push_back(death);
        else m_deaths[m_deathCount % m_deaths.size()] = death;
        m_deathCount++;
        if (tick > m_bestDeath) m_trail = m_views;
    }
    // Whatever it did after leaving the route does not count.
    if (m_lost >= 0 && m_lost < tick) {
        tick = m_lost;
        // Some portals are only for show. After enough tries, stop asking for it.
        if (++m_lostTries >= 400) {
            m_gateOff.resize(m_map.gates().size(), 0);
            m_gateOff[m_lostGate] = 1;
            m_map.dropGate(m_lostGate);
            m_lostTries = 0;
        }
        if (static_cast<int>(m_current.size()) > tick + 1) {
            m_current.resize(tick + 1);
            m_currentModes.resize(tick + 1);
            m_currentPath.resize(tick + 1);
            m_currentX.resize(tick + 1);
        }
        if (m_foundSpot) dropSpotsAfter(tick);
    }
    // It died while only copying clicks that worked before, so either the checkpoint
    // is wrong or the run is. Look at it from 0% before wasting more tries on it.
    if (tick < m_plan.pivot && tick < m_bestDeath) {
        m_foundSpot = false;
        if (m_plan.spot >= 0) {
            m_spots[m_plan.spot].visits += 50;
            // Too many paths do not work again: the checkpoint they start from is no good.
            if (++m_badSpots >= 25) {
                m_badSpots = 0;
                if (baseTick() > 0) dropBadCheckpoint();
                forgetSpots();
            }
            countFailure();
            return;
        }
        // From 0% there is no checkpoint to blame, even if this try placed some on the way.
        if (m_fromStart) {
            // The level may not do exactly the same every time. Only believe it when it happens again.
            m_doubts++;
            if (m_doubtTick != tick && m_doubts < 4) {
                m_doubtTick = tick;
                m_checkpoints.clear();
                return;
            }
            m_doubtTick = -1;
            m_doubts = 0;
            return repair(tick);
        }
        return dropBadCheckpoint();
    }
    if (m_fromStart) {
        if (m_doubts) m_unlucky++;
        m_doubtTick = -1;
        m_doubts = 0;
    }
    if (m_fromStart) m_proven = std::max(m_proven, std::min(m_plan.pivot, m_bestDeath));
    if (m_foundSpot) {
        m_runs.emplace_back(m_current.begin() + m_spotBase, m_current.end());
        m_foundSpot = false;
    }
    if (m_plan.spot >= 0) m_badSpots = 0;
    // It lived, but on a different path than the real one. What it finds from there is worth little.
    if (m_drifted && !m_fromStart && baseTick() > 0 && tick <= m_bestDeath) {
        m_foundSpot = false;
        return dropBadCheckpoint();
    }
    if (!m_fromStart) m_wrongInRow = 0;
    // The best run may already have got through where it saw no way: then it was wrong.
    if (m_firstIdea == 0 && m_firstDeath + 24 >= m_bestDeath && m_plan.spot < 0 && !m_plan.nudged && m_plan.rejoin == NEVER) m_hopeless = std::min(m_hopeless, m_plan.pivot);
    bool const better = tick > m_bestDeath;
    bool const progress = tick > m_record;
    m_record = std::max(m_record, tick);
    // Sometimes take an equally good run, so it does not stay stuck on one path.
    bool const swap = !better && tick >= m_record - 1 && m_stageTries > 20 && chance(.2f);
    if (better || swap) {
        if (swap) dropCheckpointsAfter(m_plan.pivot);
        m_best = m_current;
        m_bestModes = m_currentModes;
        m_bestPath = m_currentPath;
        m_bestX = m_currentX;
        m_bestDeath = tick;
        if (better) m_hopeless = NEVER;
        if (m_bestDeath >= static_cast<int>(m_guide.size())) { m_guide.clear(); m_guidePath.clear(); }
    }
    if (progress && (m_stage == 0 || tick > m_hardUntil)) {
        m_stage = 0;
        m_stageTries = 0;
        if (m_wallStage > 0 && tick >= m_wall - 60 && tick <= m_wall + 60) {
            // Back at the spot that was so hard before the repair: go on from there.
            m_stage = m_wallStage;
            m_hardUntil = m_wall + 600;
            m_wallStage = 0;
        }
    } else if (progress) {
        // Only a little further: keep the other paths, this one may be a dead end.
        m_stageTries = 0;
    } else {
        countFailure();
    }
    if (m_lost >= 0) dropCheckpointsAfter(m_lost - 1);
    dropCheckpointsAfter(m_bestDeath - backoff());
    // Without trust in them, everything found from a checkpoint is checked from 0% right away.
    if (m_distrust && (better || !usesCheckpoints())) m_checkpoints.clear();
    if (better && m_bestDeath > m_proven + (m_wrongStarts > 8 ? PROVE_EVERY / 4 : PROVE_EVERY)) m_checkpoints.clear();
}

std::string Solver::report() const {
    char text[300];
    std::string out;
    auto add = [&]<class... A>(char const* format, A... args) { std::snprintf(text, sizeof(text), format, args...); out += text; out += '\n'; };
    add("tries %d best %d record %d base %d checkpoints %d stage %d/%d hopeless %d proven %d", m_tries, m_bestDeath, m_record, baseTick(),
        static_cast<int>(m_checkpoints.size()), m_stage, m_stageTries, m_hopeless == NEVER ? -1 : m_hopeless, m_proven);
    add("repairs %d guide %d corrected %d spots %d bad checkpoints %d", m_repairs, static_cast<int>(m_guide.size()), m_corrected,
        static_cast<int>(m_spots.size()), static_cast<int>(m_badCheckpoints.size()));
    add("wrong starts %d (%d in a row) unlucky %d drift %.1f distrust %d wall %d/%d thinking %d", m_wrongStarts, m_wrongInRow, m_unlucky, m_worstDrift, m_distrust, m_wall, m_wallStage, m_thinking);
    add("lost at gate %d (%d tries) of %d", m_lostGate, m_lostTries, static_cast<int>(m_map.gates().size()));
    add("guesses off by %.2f on average (%d)", m_missed, m_guesses);

    // Where it dies most.
    std::map<int, std::pair<int, float>> places;
    for (auto& d : m_deaths) {
        auto& place = places[d.tick / 5 * 5];
        place.first++;
        place.second = d.y;
    }
    std::vector<std::pair<int, int>> most;
    for (auto& [tick, place] : places) most.push_back({ place.first, tick });
    std::sort(most.rbegin(), most.rend());
    out += "deaths (tick x count @ y):";
    for (size_t i = 0; i < std::min<size_t>(most.size(), 12); i++) {
        std::snprintf(text, sizeof(text), " %dx%d@%.0f", most[i].second, most[i].first, places[most[i].second].second);
        out += text;
    }
    out += '\n';
    if (m_trail.empty()) return out;

    auto& end = m_trail.back();
    out += "learned: " + m_planner.describe(end) + "\n";
    add("end of best run: tick %d x %.1f y %.2f dx %.4f dy %.4f mode %d mini %d flip %d dual %d y2 %.1f mode2 %d bounds %.0f..%.0f", end.tick, end.x, end.y, end.dx, end.dy,
        static_cast<int>(end.mode), end.mini, end.upsideDown, end.dual, end.y2, static_cast<int>(end.mode2), end.floorY, end.ceilY);
    out += "path (x y click):";
    for (size_t i = m_trail.size() > 160 ? m_trail.size() - 160 : 0; i < m_trail.size(); i += 4) {
        auto& v = m_trail[i];
        std::snprintf(text, sizeof(text), " %.0f %.1f %d;", v.x, v.y, v.tick < static_cast<int>(m_best.size()) && m_best[v.tick]);
        out += text;
    }
    out += "\nthings (kind box shape):\n";
    int shown = 0;
    auto show = [&](Thing const& t, char const* note) {
        if (++shown > 70) return;
        add("%s%d %.1f %.1f %.1f %.1f r%.1f c%d s%d t%d trim%.1f v%.2f,%.2f", note, static_cast<int>(t.kind), t.minX, t.minY, t.maxX, t.maxY, t.radius, t.corners, t.slope, t.type, t.trim, t.vx, t.vy);
    };
    float const low = end.y - 200.f, high = end.y + 200.f;
    std::vector<Thing> shownThings;
    m_map.forEachIn(end.x - 90.f, end.x + 60.f, [&](Thing const& t) {
        if (t.maxY < low || t.minY > high) return;
        for (auto& s : shownThings) if (s.minX == t.minX && s.minY == t.minY && s.maxX == t.maxX) return;
        shownThings.push_back(t);
        show(t, "");
    });
    for (auto& t : m_moving) if (t.maxX > end.x - 90.f && t.minX < end.x + 60.f && t.maxY > low && t.minY < high) show(t, "moving ");
    return out;
}

}
