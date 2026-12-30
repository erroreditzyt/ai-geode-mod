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
    void requestToggle() { m_toggle = true; }

    // Runs instead of the game's update. `step` is the game's own update.
    void update(PlayLayer* layer, float dt, std::function<void(float)> const& step);
    // Called once for every physics tick, right before the game runs it.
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
    bool sending() const { return m_sending; } // this press comes from the bot

    void restoreStats(GJGameLevel* level);

private:
    Phase m_phase = Phase::Off;
    bot::Solver m_solver;
    std::string m_summary, m_file;

    bool m_toggle = false, m_used = false, m_internal = false, m_sending = false;
    bool m_dead = false, m_won = false;
    bool m_needsRestart = false;
    bool m_exact = false;      // no checkpoints, always start from 0%
    bool m_holding = false;
    bool m_twoPlayer = false;
    bool m_wasPractice = false;
    int m_tick = 0, m_failedReplays = 0, m_idleSteps = 0;
    float m_lastX = 0.f, m_lastY = 0.f;
    bool m_hasLast = false;
    double m_owedTime = 0.0;
    cocos2d::CCLabelBMFont* m_label = nullptr; // owned by the UI layer

    int m_attempts = 0, m_jumps = 0, m_clicks = 0, m_normalPercent = 0, m_practicePercent = 0;

    void start(PlayLayer* layer);
    void stop(PlayLayer* layer, char const* message, geode::NotificationIcon icon);
    bot::LevelMap scan(PlayLayer* layer);
    void beginPhase(PlayLayer* layer, Phase phase);
    void restart(PlayLayer* layer);
    void placeCheckpoint(PlayLayer* layer);
    bool stepOnce(PlayLayer* layer, std::function<void(float)> const& step);
    void hold(GJBaseGameLayer* layer, bool down);
    void updateLabel(PlayLayer* layer);
    void saveRun();
    bool loadRun();
};
