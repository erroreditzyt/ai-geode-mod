#pragma once
// Finds the clicks that beat a level. It never guesses at physics: the game (or
// the test simulator) runs every try for real and reports the tick it died on.
//
//  1. Keep the best run so far as one hold/release value per physics tick.
//  2. After a death, go back a little and change the clicks just before it.
//  3. If nothing works, go back further and further.
//  4. When a try gets further, it becomes the new best run.
//  5. At a hard part it also remembers every different spot (height, speed, ...)
//     it has been in, and goes on from the ones it has tried least. That way one
//     bad path cannot trap it.
//  6. Most tries think ahead first (see Planner.hpp) instead of guessing.
//  7. Checkpoints can load slightly wrong, so now and then a try starts at 0%. If
//     the run breaks on the way, only that spot is repaired; the rest is kept as a
//     guide to get back to where it was.
#include "LevelMap.hpp"
#include "Planner.hpp"
#include "View.hpp"

#include <cstdint>
#include <functional>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace bot {

class Solver {
public:
    void begin(LevelMap map, uint32_t seed);

    // Fills in the moving objects around the player, where they are right now.
    using Lookup = std::function<void(View const&, std::vector<Thing>&)>;
    void setLookup(Lookup lookup) { m_lookup = std::move(lookup); }

    // Shortest hold and pause to aim for, in ticks. It only clicks faster where it has to.
    void setCalm(int gap) { m_calm = std::max(1, gap); }

    // Tick the next try has to start from. 0 is the start of the level.
    int baseTick() const { return m_checkpoints.empty() ? 0 : m_checkpoints.back(); }
    size_t checkpointCount() const { return m_checkpoints.size(); }

    void startTry();
    bool wantsCheckpoint(int tick) const;
    void checkpointPlaced(int tick) { m_checkpoints.push_back(tick); }
    bool decide(View const& view);
    void onDeath(int tick);
    void onWin() {
        m_best = m_current;
        m_bestModes = m_currentModes;
        m_bestPath = m_currentPath;
        m_bestX = m_currentX;
        m_bestDeath = static_cast<int>(m_best.size());
    }

    // A full replay from the start died here, so the checkpoints were not exact.
    // Everything before this tick is still good.
    void onReplayDeath(int tick) { repair(tick); }

    // Start from a saved run, and fill in its gamemodes while it is replayed.
    void loadRun(std::vector<uint8_t> run) {
        m_best = std::move(run);
        m_bestModes.assign(m_best.size(), Mode::Cube);
        m_bestPath.assign(m_best.size(), NOWHERE);
        m_bestX.assign(m_best.size(), NOWHERE);
        m_bestDeath = static_cast<int>(m_best.size());
    }
    void noteReplay(View const& view) {
        if (view.tick >= static_cast<int>(m_best.size())) return;
        m_bestModes[view.tick] = view.mode;
        m_bestPath[view.tick] = view.y;
        m_bestX[view.tick] = view.x;
        watch(view, view.tick > 0 && m_best[view.tick - 1]);
    }

    std::vector<uint8_t> const& best() const { return m_best; }
    // What to save: while a broken spot is being fixed, the rest of the run goes with it.
    std::vector<uint8_t> toSave() const {
        auto run = m_best;
        if (m_guide.size() > run.size()) run.insert(run.end(), m_guide.begin() + static_cast<std::ptrdiff_t>(run.size()), m_guide.end());
        return run;
    }
    // The most clicks within one second of the best run.
    int peakClicks() const {
        std::vector<int> presses;
        for (int i = 0; i < static_cast<int>(m_best.size()); i++) if (m_best[i] && (i == 0 || !m_best[i - 1])) presses.push_back(i);
        int peak = 0;
        for (size_t from = 0, to = 0; to < presses.size(); to++) {
            while (presses[to] - presses[from] >= 240) from++;
            peak = std::max(peak, static_cast<int>(to - from) + 1);
        }
        return peak;
    }
    int bestTick() const { return m_bestDeath; }
    int tries() const { return m_tries; }
    // Everything needed to see from the outside why it is stuck.
    std::string report() const;
    int lostAt() const { return m_lostGate; } // the gamemode portal it keeps missing, -1 = none
    int corrected() const { return m_corrected; } // things that were less dangerous than they looked
    int stuckLevel() const { return m_stage; }
    bool thinking() const { return m_thinking; } // false = it still has to guess here
    bool distrusts() const { return m_distrust; }
    int wrongStarts() const { return m_wrongStarts; } // checkpoints that did not work
    int repairs() const { return m_repairs; }
    bool repairing() const { return !m_guide.empty(); }
    size_t spotCount() const { return m_spots.size(); }

private:
    static constexpr float NOWHERE = -1e9f;
    enum class Ground { Idle, Hold, Random, React };
    enum class Fly { Steer, Random, Hold, Idle };

    struct Plan {
        int pivot = 0;       // clicks before this tick are copied from the best run
        int tapEnd = 0;      // hold from pivot until here
        int simpleUntil = 0; // stay idle after the tap until here
        Ground ground = Ground::Idle;
        Fly fly = Fly::Steer;
        float look = 90.f, lead = 20.f, bias = 0.f, reactAt = 30.f;
        bool oddGap = false;
        float foresee = 1.f; // how much to trust that moving objects keep moving the same way
        bool watchSecond = false; // in dual sections, react to player 2 instead of player 1
        bool lateHops = false; // UFO: hop as late as possible instead of aiming for the middle
        int meanWait = 40, meanHold = 12;
        bool nudged = false; // use m_script between pivot and the last death
        bool think = false;  // look ahead instead of guessing
        int rejoin = 1 << 30; // from here on, copy the guide
        int shift = 0;       // copy it this many ticks later
        bool trace = false;  // while flying, steer to the guide's heights instead
        Planner::Style style;
        int gap = 1; // for the guesses: do not change the click sooner than this
        int spot = -1;       // go on from this remembered spot; m_script leads to it
    };

    // A situation the player has been in, and how to get there again.
    struct Spot {
        int tick;
        int run;    // index into m_runs
        int visits; // how often it was used as a starting point
    };

    LevelMap m_map; // everything that stays where it is
    Lookup m_lookup;
    std::vector<Thing> m_moving;
    int m_movingTick = -1000;
    std::mt19937 m_rng;
    std::vector<uint8_t> m_best, m_current;
    std::vector<uint8_t> m_script; // the best run with its clicks moved a little
    std::vector<Mode> m_bestModes, m_currentModes;
    std::vector<int> m_checkpoints;
    std::vector<int> m_badCheckpoints; // loading these went differently
    std::vector<Spot> m_spots;
    std::unordered_map<uint64_t, int> m_spotIndex;
    std::vector<std::vector<uint8_t>> m_runs; // clicks from m_spotBase on
    int m_spotBase = 0;
    bool m_foundSpot = false;
    int m_hardUntil = 0; // stay careful until the run gets past this tick
    Plan m_plan;
    Planner m_planner;
    std::vector<float> m_expected; // and where that should lead
    float m_missed = 0.f;  // how far off its guesses are on average
    int m_guesses = 0;
    int m_nextGate = 0;      // the gamemode portal ahead
    int m_lost = -1;         // tick where this try left the route, -1 = still on it
    int m_lostGate = -1, m_lostTries = 0;
    int m_doubtTick = -1, m_doubts = 0; // the run died too early from 0%: once can be bad luck
    int m_unlucky = 0;       // how often it worked again after that
    // Fixes found from checkpoints kept failing from 0%: only use them to look around at
    // really hard spots, and find everything else from 0%.
    bool m_distrust = false;
    int m_distrustAt = 0, m_repairedAt = -1000, m_sameSpot = 0;
    int m_trueTries = 0; // so many tries from 0% are left to make the last fix work for real
    bool usesCheckpoints() const { return !m_distrust || (m_trueTries <= 0 && (m_stage >= 1 || m_stageTries > 50)); }
    std::vector<float> m_bestX, m_currentX; // position at every tick, to notice shifted checkpoints
    float m_worstDrift = 0.f;
    int m_wall = 0, m_wallStage = 0; // the hardest spot so far and how far back it was looking there
    std::vector<uint8_t> m_gateOff; // gates that turned out not to matter
    void checkRoute(View const& view);
    bool m_onBest = true;   // this try did exactly the same as the best run so far
    bool m_drifted = false; // the same clicks led somewhere else: the checkpoint loads wrong
    int m_wrongStarts = 0, m_wrongInRow = 0;
    int m_badSpots = 0;    // remembered paths in a row that did not work again
    struct Death { int tick; float x, y; Mode mode; bool thought; };
    std::vector<Death> m_deaths; // the last ones
    size_t m_deathCount = 0;
    std::vector<View> m_trail;   // the last moments of the best run
    std::vector<View> m_views;   // and of this try
    std::vector<uint8_t> m_idea; // what the planner wants to click, from m_ideaTick on
    int m_ideaTick = 0, m_ideaUntil = 0;
    bool m_thinking = false;
    int m_firstDeath = 0;   // the tick it expects to die on, if it sees no way through
    int m_firstIdea = -1; // 1 = the planner saw a way through, 0 = it saw none, -1 = not asked
    std::vector<float> m_bestPath, m_currentPath; // height at every tick
    // A longer run that broke somewhere. The part after the break is still worth following.
    std::vector<uint8_t> m_guide;
    std::vector<float> m_guidePath;
    int m_proven = 0;  // the best run was seen working from 0% up to here
    int m_repairs = 0, m_corrected = 0;
    bool m_fromStart = true;
    int m_calm = 1;
    int heldFor(int tick) const; // ticks since the click last changed
    int m_startTick = 0; // where this try began
    int m_bestDeath = 0;
    static constexpr int NEVER = 1 << 30;
    int m_hopeless = NEVER; // the planner sees no way out from this tick of the best run on
    int m_record = 0; // furthest so far; m_bestDeath can go one back when runs are swapped
    int m_tries = 0, m_stage = 0, m_stageTries = 0;

    int m_holdUntil = 0, m_waitUntil = 0;
    float m_target = 0.f;
    float m_hopMargin = 0.f;
    int m_targetTick = -1000;
    float m_reactedX = -1e9f;

    float real(float a, float b) { return std::uniform_real_distribution<float>(a, b)(m_rng); }
    int whole(int a, int b) { return std::uniform_int_distribution<int>(a, std::max(a, b))(m_rng); }
    bool chance(float p) { return real(0.f, 1.f) < p; }

    int backoff() const;
    void repair(int tick);
    void countFailure();
    void dropBadCheckpoint();
    void dropSpotsAfter(int tick);
    bool think(View const& view, bool& hold);
    bool followGuide(View const& view, bool& hold);
    void dropCheckpointsAfter(int tick);
    void tap(int tick, int length);
    template <class Func>
    void forEachIn(View const& view, float fromX, float toX, Func&& func);
    void lookAround(View const& view);
    void watch(View const& view, bool lastHold);
    void trustGame(View const& view);
    void randomClicks(int tick);
    int nudgeClicks(int from);
    void remember(View const& view);
    int pickSpot();
    void moveSpotBase();
    void forgetSpots();
    bool react(View const& view);
    bool steer(View const& view);
};

}
