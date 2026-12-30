#include "Bot.hpp"

#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/GJGameLevel.hpp>
#include <Geode/modify/GameStatsManager.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

using namespace geode::prelude;

$execute {
    listenForKeybindSettingPresses("toggle-key", [](Keybind const&, bool down, bool repeat, double) {
        if (down && !repeat && PlayLayer::get()) Bot::get().requestToggle();
    });
}

class $modify(BotGameLayer, GJBaseGameLayer) {
    $override
    void update(float dt) {
        auto layer = PlayLayer::get();
        if (!layer || static_cast<GJBaseGameLayer*>(layer) != this) return GJBaseGameLayer::update(dt);
        Bot::get().update(layer, dt, [this](float step) { GJBaseGameLayer::update(step); });
    }

    $override
    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        auto layer = PlayLayer::get();
        if (layer && static_cast<GJBaseGameLayer*>(layer) == this) Bot::get().onTick(this);
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
    }

    // While the bot plays, real key presses must not get mixed in.
    $override
    void handleButton(bool down, int button, bool isPlayer1) {
        auto& bot = Bot::get();
        if (bot.controlling() && !bot.sending()) return;
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }
};

class $modify(BotPlayLayer, PlayLayer) {
    $override
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        Bot::get().onNewLevel();
        return PlayLayer::init(level, dontCreateObjects);
    }

    $override
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        // GD kills the player once on purpose as a cheat test; let that through.
        auto& bot = Bot::get();
        if (!bot.controlling() || (object && object == m_anticheatSpike)) {
            return PlayLayer::destroyPlayer(player, object);
        }
        bot.onDeath();
    }

    $override
    void resetLevel() {
        Bot::get().onInterrupted();
        PlayLayer::resetLevel();
        if (Bot::get().used()) m_isTestMode = true;
    }

    $override
    void togglePracticeMode(bool practice) {
        Bot::get().onInterrupted();
        PlayLayer::togglePracticeMode(practice);
    }

    // Stops GD's auto-checkpoints from mixing with the bot's.
    $override
    void processCheckpoints() {
        if (!Bot::get().controlling()) PlayLayer::processCheckpoints();
    }

    // The song would restart many times a second while learning.
    $override
    void startMusic() {
        if (!Bot::get().hidden()) PlayLayer::startMusic();
    }

    $override
    void playPracticeMusic() {
        if (!Bot::get().hidden()) PlayLayer::playPracticeMusic();
    }

    $override
    void playEndAnimationToPos(CCPoint position) {
        auto& bot = Bot::get();
        if (bot.controlling()) bot.onEnd();
        if (!bot.hidden()) PlayLayer::playEndAnimationToPos(position);
    }

    $override
    void levelComplete() {
        auto& bot = Bot::get();
        if (bot.hidden()) return bot.onEnd();
        if (bot.used()) m_isTestMode = true; // safe mode: no stars, no progress, no leaderboard
        PlayLayer::levelComplete();
    }

    $override
    void onQuit() {
        auto& bot = Bot::get();
        bot.onInterrupted();
        Ref<GJGameLevel> level = m_level;
        bot.restoreStats(level);
        PlayLayer::onQuit();
        bot.restoreStats(level);
    }
};

// Safe mode: nothing the bot does counts towards the level or the account.
class $modify(GJGameLevel) {
    $override
    void savePercentage(int percent, bool isPracticeMode, int clicks, int attempts, bool isChkValid) {
        if (PlayLayer::get() && Bot::get().used()) return;
        GJGameLevel::savePercentage(percent, isPracticeMode, clicks, attempts, isChkValid);
    }
};

class $modify(GameStatsManager) {
    $override
    void incrementStat(char const* key, int amount) {
        if (PlayLayer::get() && Bot::get().used()) return;
        GameStatsManager::incrementStat(key, amount);
    }
};

class $modify(BotPauseLayer, PauseLayer) {
    void onAutoClear(CCObject*) {
        Bot::get().requestToggle();
        this->onResume(nullptr);
    }

    $override
    void customSetup() {
        PauseLayer::customSetup();
        auto sprite = ButtonSprite::create(Bot::get().active() ? "Stop Bot" : "Auto Clear", "goldFont.fnt", "GJ_button_01.png", .8f);
        sprite->setScale(.6f);
        auto button = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(BotPauseLayer::onAutoClear));
        button->setID("auto-clear-button"_spr);
        auto menu = CCMenu::create();
        menu->setID("auto-clear-menu"_spr);
        menu->addChild(button);
        menu->setPosition({ CCDirector::get()->getWinSize().width / 2.f, 20.f });
        this->addChild(menu, 20);
    }
};
