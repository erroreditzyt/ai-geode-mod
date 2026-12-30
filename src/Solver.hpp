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
#include "LevelMap.hpp"

#include <cstdint>
#include <functional>
#include <random>
#include <unordered_map>
#include <vector>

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

class Solver {
public:
    void begin(LevelMap map, uint32_t seed);

    // Fills in the moving objects around the player, where they are right now.
    using Lookup = std::function<void(View const&, std::vector<Thing>&)>;
    void setLookup(Lookup lookup) { m_lookup = std::move(lookup); }

    // Tick the next try has to start from. 0 is the start of the level.
    int baseTick() const { return m_checkpoints.empty() ? 0 : m_checkpoints.back(); }
    size_t checkpointCount() const { return m_checkpoints.size(); }

    void startTry();
    bool wantsCheckpoint(int tick) const;
    void checkpointPlaced(int tick) { m_checkpoints.push_back(tick); }
    bool decide(View const& view);
    void onDeath(int tick);
    void onWin() { m_best = m_current; m_bestModes = m_currentModes; m_bestDeath = static_cast<int>(m_best.size()); }

    // A full replay from the start died here, so the checkpoints were not exact.
    // Everything before this tick is still good.
    void onReplayDeath(int tick);

    // Start from a saved run, and fill in its gamemodes while it is replayed.
    void loadRun(std::vector<uint8_t> run) {
        m_best = std::move(run);
        m_bestModes.assign(m_best.size(), Mode::Cube);
        m_bestDeath = static_cast<int>(m_best.size());
    }
    void noteMode(int tick, Mode mode) {
        if (tick < static_cast<int>(m_bestModes.size())) m_bestModes[tick] = mode;
    }

    std::vector<uint8_t> const& best() const { return m_best; }
    int bestTick() const { return m_bestDeath; }
    int tries() const { return m_tries; }
    int stuckLevel() const { return m_stage; }
    size_t spotCount() const { return m_spots.size(); }

private:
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
    std::vector<Spot> m_spots;
    std::unordered_map<uint64_t, int> m_spotIndex;
    std::vector<std::vector<uint8_t>> m_runs; // clicks from m_spotBase on
    int m_spotBase = 0;
    bool m_foundSpot = false;
    int m_hardUntil = 0; // stay careful until the run gets past this tick
    Plan m_plan;
    int m_bestDeath = 0;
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
    void dropCheckpointsAfter(int tick);
    void tap(int tick, int length);
    template <class Func>
    void forEachIn(View const& view, float fromX, float toX, Func&& func);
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
