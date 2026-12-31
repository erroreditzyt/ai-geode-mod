#pragma once
#include "Solver.hpp"

#include <Geode/Geode.hpp>
#include <functional>
#include <optional>
#include <string>

// Connects the solver to Geometry Dash.
class Bot {
public:
    enum class Phase {
        Off,
        Search, // trying clicks at high speed
        Check,  // replaying the whole run at high speed from the start
        Play,   // the real run, at normal speed
        Finish  // level beaten, let the end animation play
    };

    static Bot& get();

    // Asked for by the key or the pause button; happens on the next update.
    // Not while the level is being won: stopping then would restart it and spoil the win.
    void requestToggle(PlayLayer* layer);

    // Runs instead of the game's update. `step` is the game's own update.
    void update(PlayLayer* layer, float dt, std::function<void(float)> const& step);
    // Called at every point where the game takes input. It acts once per whole tick.
    void onTick(GJBaseGameLayer* layer);
    void onDeath() { m_dead = true; }
    void onEnd() { m_won = true; }
    void onNewLevel();
    // The player restarted or changed mode by hand.
    void onInterrupted();

    bool active() const { return m_phase != Phase::Off; }
    bool controlling() const { return active() && m_phase != Phase::Finish; }
    bool hidden() const { return m_phase == Phase::Search || m_phase == Phase::Check; }
    bool used() const { return m_used; } // safe mode stays on until the level is left
    bool placing() const { return m_internal; } // this checkpoint comes from the bot
    bool sending() const { return m_sending; } // this press comes from the bot

    void restoreStats(GJGameLevel* level);

    // The finished run kept on disk for this level.
    bool hasSavedRun(PlayLayer* layer);
    // What it has learned so far on a level it has not beaten yet.
    bool hasProgress(PlayLayer* layer);
    // Deletes both of them.
    bool deleteSaved(PlayLayer* layer);
    // Writes the finished run as a .gdr2 macro and opens the folder it is in.
    bool exportMacro(PlayLayer* layer);

    // Copies what is needed to find out why it is stuck.
    bool hasReport() const { return m_solver.tries() > 0; }
    void copyReport(PlayLayer* layer);

private:
    Phase m_phase = Phase::Off;
    bot::Solver m_solver;
    // Anything in a group can be moved, scaled or switched on and off by triggers,
    // so these are looked at again and again while playing.
    struct Moving {
        GameObject* object;
        bot::Thing shape; // around its position
        float turn;       // rotation when it was measured
        float scaleX, scaleY;        // scale when it was measured
        float lastX = 0.f, lastY = 0.f;
        int lastTick = -1000;
    };
    std::vector<Moving> m_moving;
    std::string m_summary, m_key;

    bool m_toggle = false, m_used = false, m_internal = false, m_sending = false;
    bool m_dead = false, m_won = false;
    bool m_needsRestart = false;
    bool m_exact = false;      // no checkpoints, always start from 0%
    bool m_holding = false;
    bool m_twoPlayer = false;
    bool m_wasPractice = false;
    // What the player was doing at each checkpoint, to put right what GD loads wrong.
    struct Pose {
        cocos2d::CCPoint position;
        double speedY, fallSpeed;
        static Pose of(PlayerObject* player);
        bool apply(PlayerObject* player) const; // true if something was off
    };
    struct Poses { Pose first, second; bool dual = false; geode::Ref<CheckpointObject> checkpoint; };
    std::vector<Poses> m_poses;
    int m_wrongLoads = 0;
    int m_strangers = 0; // checkpoints in the way that are not from the bot
    double m_worstLoad[4] = {}; // x, y, speed and fall speed: how far off they came back at most
    int m_shifted = 0, m_lastShift = 0; // checkpoints that came back at another tick
    bool m_putRight = true; // switched when checkpoints keep failing
    int m_judgedAt = 0;
    int m_tick = 0, m_failedReplays = 0, m_furthestReplay = 0, m_failedPlays = 0, m_idleSteps = 0;
    float m_lastX = 0.f, m_lastY = 0.f, m_lastY2 = 0.f;
    bool m_hasLast = false, m_hadSecond = false;
    double m_owedTime = 0.0;
    bool m_resuming = false;    // checking saved progress, so dying is expected
    int m_progressTick = 0;     // how far the saved progress goes
    double m_lastSave = 0.0;
    // GD runs every tick in two halves and counts those. Clicks only go on whole
    // ticks (240 a second), because that is all other bots can play back.
    int m_partsPerTick = 2;
    bool m_measured = false;
    int m_firstFrame = 0; // the game's number for our tick 0
    int m_lastFrame = -1;
    float m_bestPercent = 0.f;
    cocos2d::CCLabelBMFont* m_label = nullptr; // owned by the UI layer

    int m_attempts = 0, m_jumps = 0, m_clicks = 0, m_normalPercent = 0, m_practicePercent = 0;

    void start(PlayLayer* layer);
    void stop(PlayLayer* layer, char const* message, geode::NotificationIcon icon);
    void readShape(GameObject* object, bot::Thing& thing);
    bot::LevelMap scan(PlayLayer* layer);
    void beginPhase(PlayLayer* layer, Phase phase);
    void restart(PlayLayer* layer);
    void placeCheckpoint(PlayLayer* layer);
    bool stepOnce(PlayLayer* layer, std::function<void(float)> const& step);
    void hold(GJBaseGameLayer* layer, bool down);
    void updateLabel(PlayLayer* layer);
    void findMoving(bot::View const& view, std::vector<bot::Thing>& out);
    std::string const& levelKey(PlayLayer* layer);
    void saveRun();
    void saveProgress();
    bool write(std::string const& file);
};
