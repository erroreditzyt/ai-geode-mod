#include "Bot.hpp"

#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/GJGameLevel.hpp>
#include <Geode/modify/GameStatsManager.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>

using namespace geode::prelude;

$execute {
    listenForKeybindSettingPresses("toggle-key", [](Keybind const&, bool down, bool repeat, double) {
        auto layer = PlayLayer::get();
        if (down && !repeat && layer) Bot::get().requestToggle(layer);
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
    void processQueuedButtons(float dt, bool clearInputQueue) {
        // Click at the moment real key presses count. Other bots do the same.
        GJBaseGameLayer::processQueuedButtons(dt, clearInputQueue);
        auto layer = PlayLayer::get();
        if (layer && static_cast<GJBaseGameLayer*>(layer) == this) Bot::get().onTick(this);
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

// GD's own automatic checkpoints would end up between the bot's.
class $modify(PlayerObject) {
    $override
    void tryPlaceCheckpoint() {
        auto& bot = Bot::get();
        if (PlayLayer::get() && bot.controlling() && !bot.placing()) return;
        PlayerObject::tryPlaceCheckpoint();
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
    struct Fields {
        CCMenu* menu = nullptr;
    };

    void onAutoClear(CCObject*) {
        if (auto layer = PlayLayer::get()) Bot::get().requestToggle(layer);
        this->onResume(nullptr);
    }

    void onDeleteRun(CCObject*) {
        Ref<BotPauseLayer> self = this;
        createQuickPopup(
            "Delete",
            "Delete everything the bot saved for this level? It will have to <cr>learn it again</c>.",
            "Cancel", "Delete",
            [self](FLAlertLayer*, bool confirmed) {
                auto layer = PlayLayer::get();
                if (!confirmed || !layer) return;
                bool const deleted = Bot::get().deleteSaved(layer);
                Notification::create(
                    deleted ? "Deleted" : "Could not delete it",
                    deleted ? NotificationIcon::Success : NotificationIcon::Error
                )->show();
                self->showButtons();
            }
        );
    }

    void onReport(CCObject*) {
        if (auto layer = PlayLayer::get()) Bot::get().copyReport(layer);
    }

    void onGetMacro(CCObject*) {
        auto layer = PlayLayer::get();
        bool const saved = layer && Bot::get().exportMacro(layer);
        Notification::create(
            saved ? "Macro saved, opening its folder" : "Could not save the macro",
            saved ? NotificationIcon::Success : NotificationIcon::Error
        )->show();
    }

    void addButton(char const* text, char const* texture, float x, SEL_MenuHandler callback, std::string const& id) {
        auto sprite = ButtonSprite::create(text, "goldFont.fnt", texture, .8f);
        sprite->setScale(.6f);
        auto button = CCMenuItemSpriteExtra::create(sprite, this, callback);
        button->setPosition({ x, 0.f });
        button->setID(id);
        m_fields->menu->addChild(button);
    }

    void showButtons() {
        m_fields->menu->removeAllChildren();
        auto& bot = Bot::get();
        auto layer = PlayLayer::get();
        auto const start = menu_selector(BotPauseLayer::onAutoClear);
        auto const remove = menu_selector(BotPauseLayer::onDeleteRun);
        if (bot.active()) {
            bool const report = bot.hasReport();
            this->addButton("Stop Bot", "GJ_button_06.png", report ? -50.f : 0.f, start, "auto-clear-button"_spr);
            if (report) this->addButton("Copy Report", "GJ_button_04.png", 45.f, menu_selector(BotPauseLayer::onReport), "report-button"_spr);
        } else if (layer && bot.hasSavedRun(layer)) {
            this->addButton("Play Saved Run", "GJ_button_01.png", -75.f, start, "auto-clear-button"_spr);
            this->addButton("Get Macro", "GJ_button_02.png", 20.f, menu_selector(BotPauseLayer::onGetMacro), "get-macro-button"_spr);
            this->addButton("Delete", "GJ_button_06.png", 90.f, remove, "delete-run-button"_spr);
        } else if (layer && bot.hasProgress(layer)) {
            this->addButton("Keep Learning", "GJ_button_01.png", -35.f, start, "auto-clear-button"_spr);
            this->addButton("Delete", "GJ_button_06.png", 50.f, remove, "delete-run-button"_spr);
        } else {
            this->addButton("Auto Clear", "GJ_button_01.png", 0.f, start, "auto-clear-button"_spr);
        }
    }

    $override
    void customSetup() {
        PauseLayer::customSetup();
        auto menu = CCMenu::create();
        menu->setID("auto-clear-menu"_spr);
        menu->setPosition({ CCDirector::get()->getWinSize().width / 2.f, 20.f });
        this->addChild(menu, 20);
        m_fields->menu = menu;
        this->showButtons();
    }
};
