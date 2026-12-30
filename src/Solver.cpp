#include "Solver.hpp"

#include <iterator>

namespace bot {

namespace {
    constexpr int CHECKPOINT_GAP = 90;
    constexpr int TRIES_PER_STAGE = 130;
    // How far before the death to change things, in ticks (240 = one second).
    constexpr int BACKOFF[] = { 60, 120, 220, 380, 620, 1000, 1600, 2600 };
    constexpr size_t MAX_SPOTS = 60000;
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

int Solver::backoff() const { return BACKOFF[std::min(m_stage, STAGES - 1)]; }

void Solver::dropCheckpointsAfter(int tick) {
    while (!m_checkpoints.empty() && m_checkpoints.back() > tick) m_checkpoints.pop_back();
}

void Solver::startTry() {
    m_tries++;
    m_current.assign(m_best.begin(), m_best.begin() + std::min<size_t>(baseTick(), m_best.size()));
    m_currentModes.assign(m_bestModes.begin(), m_bestModes.begin() + std::min<size_t>(baseTick(), m_bestModes.size()));
    m_holdUntil = m_waitUntil = 0;
    m_targetTick = -1000;
    m_reactedX = -1e9f;
    m_movingTick = -1000;

    Plan p;
    int const base = baseTick();
    if (m_bestDeath <= base) {
        p.pivot = base;
        p.look = 90.f;
        m_plan = p;
        return;
    }

    moveSpotBase();
    int const window = std::min(backoff(), m_bestDeath - base);
    int const at = std::clamp(m_bestDeath - 1, 0, static_cast<int>(m_bestModes.size()) - 1);
    bool const flying = isFlying(m_bestModes[at]);
    int const n = m_stageTries;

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

    int const spot = m_stage >= 1 && chance(.95f) ? pickSpot() : -1;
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

    bool const sweep = m_stage < 2 && (flying ? n % 3 == 2 : n < 128 && n % 4 != 3);
    if (sweep) {
        // One tap, tried at every moment before the death.
        int offset = 1 + spreadOut((flying ? n / 3 : n - n / 4) & 127) * std::max(window, 1) / 128;
        p.pivot = m_bestDeath - offset;
        p.tapEnd = p.pivot + (flying ? whole(1, 40) : (m_stage == 0 && n % 2 ? 5 : whole(3, 70)));
        p.simpleUntil = m_bestDeath + 25;
    } else {
        p.pivot = m_bestDeath - 1 - static_cast<int>(real(0.f, 1.f) * window);
        float g = real(0.f, 1.f);
        p.ground = g < .4f ? Ground::React : g < .85f ? Ground::Random : g < .93f ? Ground::Hold : Ground::Idle;
        float f = real(0.f, 1.f);
        p.fly = f < .8f ? Fly::Steer : f < .94f ? Fly::Random : f < .97f ? Fly::Hold : Fly::Idle;
    }
    if (p.ground == Ground::Idle && chance(.5f)) p.ground = Ground::React;
    p.pivot = std::clamp(p.pivot, base, m_bestDeath - 1);
    if (!sweep && chance(.4f)) {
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
    if (tick < 5 || tick - baseTick() < CHECKPOINT_GAP) return false;
    // Only while released, so loading it can never disagree about a held button.
    if (static_cast<int>(m_current.size()) != tick) return false;
    for (int i = tick - 3; i < tick; i++) if (m_current[i]) return false;
    return tick > m_bestDeath || (m_plan.spot < 0 && tick <= m_plan.pivot && tick <= m_bestDeath - backoff());
}

void Solver::tap(int tick, int length) {
    m_holdUntil = tick + length;
    m_waitUntil = m_holdUntil + 2;
}

void Solver::randomClicks(int tick) {
    if (tick < m_waitUntil) return;
    if (chance(1.f / m_plan.meanWait)) tap(tick, 1 + whole(0, m_plan.meanHold * 2));
}

// Calls func for everything in this slice of the level. Moving objects are given
// where they should be by the time the player gets there.
template <class Func>
void Solver::forEachIn(View const& v, float fromX, float toX, Func&& func) {
    m_map.forEachIn(fromX, toX, func);
    if (!m_lookup) return;
    if (v.tick - m_movingTick >= 6 || v.tick < m_movingTick) {
        m_movingTick = v.tick;
        m_moving.clear();
        m_lookup(v, m_moving);
    }
    float const speed = std::max(std::abs(v.dx), .1f);
    int const age = v.tick - m_movingTick;
    for (auto t : m_moving) {
        float const x = std::clamp(v.x, t.minX, t.maxX);
        float const ticks = (std::min(std::abs(x - v.x) / speed, 240.f)) * m_plan.foresee + static_cast<float>(age);
        t.minX += t.vx * ticks;
        t.maxX += t.vx * ticks;
        t.minY += t.vy * ticks;
        t.maxY += t.vy * ticks;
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
            if (t.kind == Kind::Solid || t.kind == Kind::Hazard) walls.push_back({ t.minY, t.maxY });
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

bool Solver::decide(View const& real) {
    int const t = real.tick;
    View const v = real.dual && m_plan.watchSecond ? real.second() : real;
    if (m_stage >= 1 && t % 8 == 0 && t > baseTick() && t >= m_plan.pivot) remember(real);
    bool hold = false;
    if (m_plan.spot >= 0 && t < m_plan.pivot) {
        hold = m_script[t];
    } else if (t < m_plan.pivot && t < static_cast<int>(m_best.size())) {
        hold = m_best[t];
    } else if (m_plan.nudged && t < static_cast<int>(m_script.size())) {
        hold = m_script[t];
    } else if (t < m_plan.tapEnd) {
        hold = true;
    } else if (t < m_plan.simpleUntil) {
        hold = false;
    } else if (isFlying(v.mode)) {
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
    m_current.resize(t + 1, 0);
    m_currentModes.resize(t + 1, v.mode);
    m_current[t] = hold;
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
    if (base > m_spotBase) return forgetSpots(); // spots on other paths cannot be reached any more
    for (auto& run : m_runs) run.insert(run.begin(), m_best.begin() + base, m_best.begin() + m_spotBase);
    m_spotBase = base;
}

void Solver::onDeath(int tick) {
    if (m_foundSpot) {
        m_runs.emplace_back(m_current.begin() + m_spotBase, m_current.end());
        m_foundSpot = false;
    }
    bool const better = tick > m_bestDeath;
    // Sometimes take an equally good run, so it does not stay stuck on one path.
    bool const swap = !better && tick >= m_bestDeath - 1 && m_stageTries > 20 && chance(.2f);
    if (better || swap) {
        if (swap) dropCheckpointsAfter(m_plan.pivot);
        m_best = m_current;
        m_bestModes = m_currentModes;
        m_bestDeath = tick;
    }
    if (better && (m_stage == 0 || tick > m_hardUntil)) {
        m_stage = 0;
        m_stageTries = 0;
    } else if (better) {
        // Only a little further: keep the other paths, this one may be a dead end.
        m_stageTries = 0;
    } else if (++m_stageTries >= (m_stage == 0 ? TRIES_PER_STAGE : TRIES_PER_STAGE * 3)) {
        m_stageTries = 0;
        if (m_stage == 0) m_hardUntil = m_bestDeath + 600;
        m_stage++;
        if (m_stage >= STAGES) {
            m_stage = 1;
            forgetSpots();
        }
    }
    dropCheckpointsAfter(m_bestDeath - backoff());
}

void Solver::onReplayDeath(int tick) {
    m_checkpoints.clear();
    m_best.resize(std::min<size_t>(m_best.size(), tick + 1));
    m_bestModes.resize(m_best.size(), Mode::Cube);
    m_bestDeath = tick;
    m_stage = m_stageTries = 0;
    forgetSpots();
}

}
