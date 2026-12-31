#include "Bot.hpp"
#include "Macro.hpp"

#include <asp/fs.hpp>
#include <cctype>
#include <chrono>
#include <sstream>
#include <tuple>

using namespace geode::prelude;
using namespace bot;

namespace {
    // Every update is exactly one physics step, in the search and in the final
    // run, so both play out the same.
    constexpr float STEP = 1.f / 240.f;
    constexpr int MAX_TICKS = 240 * 60 * 30;

    Mode modeOf(PlayerObject* p) {
        if (p->m_isShip) return Mode::Ship;
        if (p->m_isBall) return Mode::Ball;
        if (p->m_isBird) return Mode::Ufo;
        if (p->m_isDart) return Mode::Wave;
        if (p->m_isRobot) return Mode::Robot;
        if (p->m_isSpider) return Mode::Spider;
        if (p->m_isSwing) return Mode::Swing;
        return Mode::Cube;
    }

    // Speed changes have no type of their own.
    bool isSpeed(int id) { return (id >= 200 && id <= 203) || id == 1334; }

    // What a portal does, for planning past it.
    void readPortal(GameObjectType type, Thing& thing) {
        auto to = [&](Mode mode) { thing.effect = Effect::ToMode; thing.toMode = mode; };
        switch (type) {
            case GameObjectType::InverseGravityPortal: thing.effect = Effect::FlipOn; break;
            case GameObjectType::NormalGravityPortal: thing.effect = Effect::FlipOff; break;
            case GameObjectType::GravityTogglePortal: thing.effect = Effect::FlipSwap; break;
            case GameObjectType::RegularSizePortal: thing.effect = Effect::ToBig; break;
            case GameObjectType::MiniSizePortal: thing.effect = Effect::ToMini; break;
            case GameObjectType::ShipPortal: to(Mode::Ship); break;
            case GameObjectType::CubePortal: to(Mode::Cube); break;
            case GameObjectType::BallPortal: to(Mode::Ball); break;
            case GameObjectType::UfoPortal: to(Mode::Ufo); break;
            case GameObjectType::WavePortal: to(Mode::Wave); break;
            case GameObjectType::RobotPortal: to(Mode::Robot); break;
            case GameObjectType::SpiderPortal: to(Mode::Spider); break;
            case GameObjectType::SwingPortal: to(Mode::Swing); break;
            default: break;
        }
    }

    std::optional<Kind> kindOf(GameObjectType type) {
        switch (type) {
            case GameObjectType::Solid:
            case GameObjectType::Slope:
            case GameObjectType::Breakable:
                return Kind::Solid;
            case GameObjectType::Hazard:
            case GameObjectType::AnimatedHazard:
                return Kind::Hazard;
            case GameObjectType::YellowJumpRing:
            case GameObjectType::PinkJumpRing:
            case GameObjectType::RedJumpRing:
            case GameObjectType::GravityRing:
            case GameObjectType::GreenRing:
            case GameObjectType::DropRing:
            case GameObjectType::CustomRing:
            case GameObjectType::DashRing:
            case GameObjectType::GravityDashRing:
            case GameObjectType::SpiderOrb:
            case GameObjectType::TeleportOrb:
                return Kind::Orb;
            case GameObjectType::YellowJumpPad:
            case GameObjectType::PinkJumpPad:
            case GameObjectType::RedJumpPad:
            case GameObjectType::GravityPad:
            case GameObjectType::SpiderPad:
                return Kind::Pad;
            case GameObjectType::InverseGravityPortal:
            case GameObjectType::NormalGravityPortal:
            case GameObjectType::GravityTogglePortal:
            case GameObjectType::ShipPortal:
            case GameObjectType::CubePortal:
            case GameObjectType::BallPortal:
            case GameObjectType::UfoPortal:
            case GameObjectType::WavePortal:
            case GameObjectType::RobotPortal:
            case GameObjectType::SpiderPortal:
            case GameObjectType::SwingPortal:
            case GameObjectType::RegularSizePortal:
            case GameObjectType::MiniSizePortal:
            case GameObjectType::DualPortal:
            case GameObjectType::SoloPortal:
            case GameObjectType::TeleportPortal:
            case GameObjectType::InverseMirrorPortal:
            case GameObjectType::NormalMirrorPortal:
                return Kind::Portal;
            default:
                return std::nullopt;
        }
    }

    char const* modePortalName(GameObjectType type) {
        switch (type) {
            case GameObjectType::ShipPortal: return "ship";
            case GameObjectType::CubePortal: return "cube";
            case GameObjectType::BallPortal: return "ball";
            case GameObjectType::UfoPortal: return "ufo";
            case GameObjectType::WavePortal: return "wave";
            case GameObjectType::RobotPortal: return "robot";
            case GameObjectType::SpiderPortal: return "spider";
            case GameObjectType::SwingPortal: return "swing";
            default: return nullptr;
        }
    }

    // Changes whenever the level changes, so an old run is never used on a new version.
    uint64_t fingerprint(std::string const& text) {
        uint64_t hash = 14695981039346656037ull;
        for (unsigned char c : text) hash = (hash ^ c) * 1099511628211ull;
        return hash;
    }

    std::string runName(std::string const& key) { return "run3-" + key + ".txt"; }
    std::string progressName(std::string const& key) { return "progress3-" + key + ".txt"; }
    // From before 1.4.0, with clicks on half ticks.
    std::string oldRunName(std::string const& key) { return "run-" + key + ".txt"; }
    std::string oldProgressName(std::string const& key) { return "progress-" + key + ".txt"; }

    struct SavedRun {
        std::vector<uint8_t> ticks;
        int firstFrame = 0;
    };

    // "auto-clear 3", the game's number for the first tick, then the length of each release/hold in turn.
    std::string encode(std::vector<uint8_t> const& run, int firstFrame) {
        std::string out = fmt::format("auto-clear 3 {}", firstFrame);
        uint8_t current = 0;
        int length = 0;
        for (auto value : run) {
            if (value != current) {
                out += fmt::format(" {}", length);
                current = value;
                length = 0;
            }
            length++;
        }
        return out + fmt::format(" {}\n", length);
    }

    std::optional<SavedRun> readRun(std::string const& file) {
        auto res = file::readString(Mod::get()->getSaveDir() / file);
        if (!res) return std::nullopt;
        std::istringstream in(res.unwrap());
        std::string name;
        int version = 0;
        SavedRun run;
        if (!(in >> name >> version) || name != "auto-clear" || version < 1 || version > 3) return std::nullopt;
        int extra = version == 1 ? 2 : 0; // version 1 had two half ticks per tick and no number
        if (version > 1 && !(in >> extra)) return std::nullopt;
        if (version == 3) run.firstFrame = extra;
        uint8_t value = 0;
        for (int length; in >> length; value ^= 1) {
            if (length < 0 || run.ticks.size() + length > static_cast<size_t>(MAX_TICKS) * 2) return std::nullopt;
            run.ticks.insert(run.ticks.end(), length, value);
        }
        if (run.ticks.empty()) return std::nullopt;
        if (version < 3 && extra > 1) {
            // Keep one value per whole tick. A click can move by half a tick, so
            // the result has to be checked again.
            std::vector<uint8_t> whole;
            for (size_t i = 0; i < run.ticks.size(); i += static_cast<size_t>(extra)) whole.push_back(run.ticks[i]);
            run.ticks = std::move(whole);
        }
        return run;
    }
}

Bot& Bot::get() {
    static Bot instance;
    return instance;
}

LevelMap Bot::scan(PlayLayer* layer) {
    LevelMap map;
    int counts[5] = {};
    m_moving.clear();
    std::vector<std::pair<float, char const*>> modes;
    for (auto obj : CCArrayExt<GameObject*>(layer->m_objects)) {
        if (!obj || obj->m_isNoTouch) continue;
        auto kind = kindOf(obj->m_objectType);
        if (isSpeed(obj->m_objectID)) kind = Kind::Portal;
        if (!kind || (*kind == Kind::Solid && obj->m_isPassable)) continue;

        auto pos = obj->getPosition();
        CCRect rect = obj->getObjectRect();
        if (*kind == Kind::Hazard && obj->m_objectRadius > 0.f) {
            float r = obj->m_objectRadius * std::max(std::abs(obj->getScaleX()), std::abs(obj->getScaleY()));
            rect = CCRect(pos.x - r, pos.y - r, r * 2.f, r * 2.f);
        }
        Thing thing{ *kind, rect.getMinX(), rect.getMinY(), rect.getMaxX(), rect.getMaxY() };
        thing.type = static_cast<int>(obj->m_objectType);
        this->readShape(obj, thing);
        if (*kind == Kind::Portal && !isSpeed(obj->m_objectID)) readPortal(obj->m_objectType, thing);
        counts[static_cast<int>(*kind)]++;
        if (obj->m_groupCount > 0) {
            float const x = static_cast<float>(obj->m_positionX), y = static_cast<float>(obj->m_positionY);
            thing.shift(-x, -y);
            m_moving.push_back({ obj, thing, obj->getRotation(), obj->getScaleX(), obj->getScaleY() });
        }
        else map.add(thing);
        if (auto name = modePortalName(obj->m_objectType)) modes.push_back({ pos.x, name });
    }
    map.build();

    std::sort(modes.begin(), modes.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::string order;
    for (auto& [x, name] : modes) {
        log::info("Scan: {} portal at x = {}", name, x);
        if (order.size() < 60) order += fmt::format("{}{}", order.empty() ? "" : " > ", name);
        else if (!order.ends_with("...")) order += " ...";
    }
    m_summary = fmt::format(
        "{} spikes, {} blocks, {} orbs, {} pads, {} portals, {} can move",
        counts[static_cast<int>(Kind::Hazard)], counts[static_cast<int>(Kind::Solid)], counts[static_cast<int>(Kind::Orb)],
        counts[static_cast<int>(Kind::Pad)], counts[static_cast<int>(Kind::Portal)], m_moving.size()
    );
    if (!order.empty()) m_summary += "\nModes: " + order;
    log::info("Scan: {}", m_summary);
    return map;
}

// Saws are round, slopes are triangles and turned spikes are tilted. Seen as plain
// boxes, they would close gaps that are really open.
void Bot::readShape(GameObject* obj, Thing& thing) {
    if (thing.kind == Kind::Hazard && obj->m_objectRadius > 0.f) {
        thing.radius = (thing.maxX - thing.minX) / 2.f;
        return;
    }
    if (thing.kind != Kind::Solid && thing.kind != Kind::Hazard) return;
    if (obj->m_objectType == GameObjectType::Slope) {
        bool const floor = obj->slopeFloorTop(), rises = obj->m_slopeUphill;
        float const l = thing.minX, r = thing.maxX, d = thing.minY, u = thing.maxY;
        thing.slope = floor ? 1 : -1;
        thing.corners = 3;
        thing.at[0] = { l, rises ? d : u }; // the surface goes from the first to the second
        thing.at[1] = { r, rises ? u : d };
        thing.at[2] = { rises == floor ? r : l, floor ? d : u };
        if (obj->m_slopeIsHazard) thing.kind = Kind::Hazard;
        return;
    }
    if (!obj->m_shouldUseOuterOb || !obj->m_orientedBox) return;
    auto& box = obj->m_orientedBox->m_corners;
    for (auto& p : box) {
        if (p.x < thing.minX - 3.f || p.x > thing.maxX + 3.f || p.y < thing.minY - 3.f || p.y > thing.maxY + 3.f) return;
    }
    thing.corners = 4;
    for (int i = 0; i < 4; i++) thing.at[i] = { box[i].x, box[i].y };
}

// Reads where the moving objects near the player are, and how fast they go.
void Bot::findMoving(View const& view, std::vector<Thing>& out) {
    constexpr float AROUND = 420.f;
    for (auto& m : m_moving) {
        float const x = static_cast<float>(m.object->m_positionX);
        if (std::abs(x - view.x) > AROUND + m.shape.maxX - m.shape.minX) continue;
        float const y = static_cast<float>(m.object->m_positionY);
        int const ticks = view.tick - m.lastTick;
        bool const known = ticks > 0 && ticks <= 12;
        float const vx = known ? (x - m.lastX) / static_cast<float>(ticks) : 0.f;
        float const vy = known ? (y - m.lastY) / static_cast<float>(ticks) : 0.f;
        m.lastX = x;
        m.lastY = y;
        m.lastTick = view.tick;
        if (m.object->m_isGroupDisabled) continue; // switched off right now

        float const sx = m.scaleX != 0.f ? std::abs(m.object->getScaleX() / m.scaleX) : 1.f;
        float const sy = m.scaleY != 0.f ? std::abs(m.object->getScaleY() / m.scaleY) : 1.f;
        Thing thing = m.shape;
        thing.minX *= sx; thing.maxX *= sx;
        thing.minY *= sy; thing.maxY *= sy;
        thing.radius *= std::max(sx, sy);
        if (thing.corners) {
            float const turned = -CC_DEGREES_TO_RADIANS(m.object->getRotation() - m.turn), c = std::cos(turned), s = std::sin(turned);
            bool const turning = std::abs(turned) > .01f && !thing.slope;
            float left = 1e9f, right = -1e9f, down = 1e9f, up = -1e9f;
            for (int i = 0; i < thing.corners; i++) {
                auto& [px, py] = thing.at[i];
                px *= sx;
                py *= sy;
                if (turning) std::tie(px, py) = std::pair{ px * c - py * s, px * s + py * c };
                left = std::min(left, px); right = std::max(right, px);
                down = std::min(down, py); up = std::max(up, py);
            }
            thing.minX = left; thing.maxX = right;
            thing.minY = down; thing.maxY = up;
        }
        thing.shift(x, y);
        // A jump this big is a teleport, not a speed.
        if (std::abs(vx) < 10.f && std::abs(vy) < 10.f) {
            thing.vx = vx;
            thing.vy = vy;
        }
        out.push_back(thing);
    }
}

void Bot::requestToggle(PlayLayer* layer) {
    if (m_phase == Phase::Finish || layer->m_levelEndAnimationStarted || layer->m_hasCompletedLevel) {
        Notification::create("Auto Clear: the level is already beaten", NotificationIcon::Info)->show();
        return;
    }
    m_toggle = true;
}

Bot::Pose Bot::Pose::of(PlayerObject* player) {
    return { player->getPosition(), player->m_yVelocity, player->m_fallSpeed };
}

bool Bot::Pose::apply(PlayerObject* player) const {
    auto const now = player->getPosition();
    bool const moved = now.x != position.x || now.y != position.y;
    bool const off = moved || player->m_yVelocity != speedY || player->m_fallSpeed != fallSpeed;
    if (moved) player->setPosition(position);
    player->m_yVelocity = speedY;
    player->m_fallSpeed = fallSpeed;
    return off;
}

void Bot::start(PlayLayer* layer) {
    if (layer->m_isPlatformer) {
        Notification::create("Auto Clear does not work on platformer levels", NotificationIcon::Error)->show();
        return;
    }
    auto level = layer->m_level;
    if (!m_used) {
        m_attempts = level->m_attempts.value();
        m_jumps = level->m_jumps.value();
        m_clicks = level->m_clicks.value();
        m_normalPercent = level->m_normalPercent.value();
        m_practicePercent = level->m_practicePercent;
    }
    m_used = true;
    m_wasPractice = layer->m_isPracticeMode;
    m_twoPlayer = layer->m_levelSettings->m_twoPlayerMode;
    m_exact = Mod::get()->getSettingValue<bool>("exact-mode");
    m_failedReplays = m_furthestReplay = m_failedPlays = m_idleSteps = m_wrongLoads = m_judgedAt = m_shifted = m_lastShift = 0;
    m_putRight = true;
    m_strangers = 0;
    for (auto& worst : m_worstLoad) worst = 0.0;
    m_poses.clear();

    this->levelKey(layer);
    m_solver.begin(this->scan(layer), 12345u);
    auto const cps = static_cast<int>(Mod::get()->getSettingValue<int64_t>("target-cps"));
    m_solver.setCalm(cps > 0 ? (120 + cps / 2) / cps : 1); // a hold and a pause per click, 240 ticks a second
    if (!m_moving.empty()) {
        m_solver.setLookup([this](View const& view, std::vector<Thing>& out) { this->findMoving(view, out); });
    }
    m_resuming = false;
    m_progressTick = 0;
    m_lastSave = 0.0;
    m_measured = false;
    m_firstFrame = 0;
    m_lastFrame = -1;
    m_bestPercent = 0.f;
    if (auto run = readRun(runName(m_key))) {
        // Already checked, so play it right away. If it dies anyway, the bot goes
        // back to learning from that spot.
        m_firstFrame = run->firstFrame;
        m_solver.loadRun(std::move(run->ticks));
        this->beginPhase(layer, Phase::Play);
    } else if (auto progress = [&] {
        for (auto& name : { progressName(m_key), oldRunName(m_key), oldProgressName(m_key) }) {
            if (auto found = readRun(name)) return found;
        }
        return std::optional<SavedRun>();
    }()) {
        // Replay what it knows from 0% to see how far that really gets.
        m_solver.loadRun(std::move(progress->ticks));
        m_progressTick = m_solver.bestTick();
        m_resuming = true;
        this->beginPhase(layer, Phase::Check);
    } else {
        this->beginPhase(layer, Phase::Search);
    }
}

void Bot::beginPhase(PlayLayer* layer, Phase phase) {
    m_phase = phase;
    m_owedTime = 0.0;
    // Checkpoints only exist in practice mode. Final runs use normal mode.
    bool const practice = phase == Phase::Search;
    if (layer->m_isPracticeMode != practice) {
        m_poses.clear(); // leaving practice mode deletes the checkpoints
        m_internal = true;
        layer->togglePracticeMode(practice);
        m_internal = false;
    }
    m_needsRestart = true;
}

void Bot::stop(PlayLayer* layer, char const* message, NotificationIcon icon) {
    if (!this->active()) return;
    this->saveProgress();
    this->hold(layer, false);
    m_phase = Phase::Off;
    m_internal = true;
    if (layer->m_isPracticeMode) layer->removeAllCheckpoints();
    if (layer->m_isPracticeMode != m_wasPractice) layer->togglePracticeMode(m_wasPractice);
    layer->resetLevel();
    m_internal = false;
    layer->m_isTestMode = true;
    this->updateLabel(layer);
    Notification::create(message, icon)->show();
}

void Bot::onInterrupted() {
    if (m_internal || !this->active()) return;
    this->saveProgress();
    m_phase = Phase::Off;
    m_holding = false;
    if (m_label) m_label->setVisible(false);
}

void Bot::onNewLevel() {
    m_phase = Phase::Off;
    m_toggle = m_holding = m_used = false;
    m_label = nullptr; // went away with the old level
    m_key.clear();
    m_moving.clear(); // these objects are gone
}

void Bot::restoreStats(GJGameLevel* level) {
    if (!m_used || !level) return;
    level->m_attempts = m_attempts;
    level->m_jumps = m_jumps;
    level->m_clicks = m_clicks;
    level->m_normalPercent = m_normalPercent;
    level->m_practicePercent = m_practicePercent;
}

void Bot::hold(GJBaseGameLayer* layer, bool down) {
    if (m_holding == down) return;
    m_holding = down;
    m_sending = true;
    layer->handleButton(down, static_cast<int>(PlayerButton::Jump), true);
    if (m_twoPlayer) layer->handleButton(down, static_cast<int>(PlayerButton::Jump), false);
    m_sending = false;
}

// Goes back to where the next try starts.
void Bot::restart(PlayLayer* layer) {
    m_needsRestart = false;
    this->hold(layer, false);
    m_internal = true;

    bool const search = m_phase == Phase::Search;
    auto count = [&] { return layer->m_checkpointArray ? layer->m_checkpointArray->count() : 0u; };
    if (!search || m_exact) {
        if (count() > 0) layer->removeAllCheckpoints();
    } else {
        // GD always goes back to the newest one. It places some by itself too, so count
        // on nothing: remove until the newest one really is the bot's.
        m_poses.resize(std::min(m_poses.size(), m_solver.checkpointCount()));
        CheckpointObject* const wanted = m_poses.empty() ? nullptr : m_poses.back().checkpoint.data();
        while (count() > 0 && layer->m_checkpointArray->lastObject() != wanted) {
            auto before = count();
            bool const own = std::any_of(m_poses.begin(), m_poses.end(), [&](Poses const& p) { return p.checkpoint.data() == layer->m_checkpointArray->lastObject(); });
            if (!own) m_strangers++;
            layer->removeCheckpoint(false); // the newest one
            if (count() >= before) break;
        }
        bool const ready = wanted ? count() > 0 && layer->m_checkpointArray->lastObject() == wanted : count() == 0;
        if (!ready || m_poses.size() != m_solver.checkpointCount()) {
            log::warn("Lost a checkpoint, switching to exact mode");
            m_exact = true;
            layer->removeAllCheckpoints();
        }
    }
    layer->resetLevel();
    m_internal = false;

    m_poses.resize(std::min(m_poses.size(), m_solver.checkpointCount()));
    // If checkpoints keep failing, find out whether they work better the other way.
    if (m_solver.wrongStarts() >= m_judgedAt + 6) {
        m_judgedAt = m_solver.wrongStarts();
        m_putRight = !m_putRight;
    }
    if (search && !m_exact && m_putRight && !m_poses.empty() && m_poses.size() == m_solver.checkpointCount()) {
        auto& pose = m_poses.back();
        auto const at = layer->m_player1->getPosition();
        double const off4[4] = { std::abs(at.x - pose.first.position.x), std::abs(at.y - pose.first.position.y),
            std::abs(layer->m_player1->m_yVelocity - pose.first.speedY), std::abs(layer->m_player1->m_fallSpeed - pose.first.fallSpeed) };
        for (int i = 0; i < 4; i++) m_worstLoad[i] = std::max(m_worstLoad[i], off4[i]);
        bool off = pose.first.apply(layer->m_player1);
        if (pose.dual && layer->m_player2 && pose.second.apply(layer->m_player2)) off = true;
        if (off && m_wrongLoads++ == 0) log::info("Checkpoints load slightly wrong here, putting the player right");
    }

    layer->m_isTestMode = true;
    layer->m_extraDelta = 0.0;
    GameToolbox::fast_srand(1); // random triggers do the same thing every time

    m_tick = search && !m_exact ? m_solver.baseTick() : 0;
    m_lastFrame = m_tick > 0 ? m_firstFrame + m_tick - 1 : -1;
    m_dead = m_won = m_hasLast = m_hadSecond = false;
    for (auto& m : m_moving) m.lastTick = -1000;
    if (search) m_solver.startTry();
}

void Bot::placeCheckpoint(PlayLayer* layer) {
    if (!m_exact) {
        auto before = layer->m_checkpointArray->count();
        m_internal = true;
        auto const made = layer->markCheckpoint();
        m_internal = false;
        if (layer->m_checkpointArray->count() != before + 1) return;
        auto const checkpoint = static_cast<CheckpointObject*>(layer->m_checkpointArray->lastObject());
        if (made && made != checkpoint) return;
        m_poses.resize(m_solver.checkpointCount());
        bool const dual = layer->m_gameState.m_isDualMode && layer->m_player2;
        m_poses.push_back({ Pose::of(layer->m_player1), Pose::of(dual ? layer->m_player2 : layer->m_player1), dual, checkpoint });
    }
    m_solver.checkpointPlaced(m_tick);
}

void Bot::onTick(GJBaseGameLayer* layer) {
    if (!this->controlling() || m_dead || m_won) return;
    int const frame = static_cast<int>(layer->m_gameState.m_currentProgress) / m_partsPerTick;
    if (frame == m_lastFrame) return; // still the same tick
    m_lastFrame = frame;
    if (m_tick > 0 && !m_hasLast) {
        // Just loaded a checkpoint. Is it really the tick it was placed at? One tick
        // off is enough to put every click of a wave in the wrong place.
        int const shift = frame - (m_firstFrame + m_tick);
        if (shift != 0 && std::abs(shift) <= 6 && m_tick + shift > 0) {
            m_tick += shift;
            m_lastShift = shift;
            if (m_shifted++ == 0) log::info("Checkpoints come back {} ticks off, lining up", shift);
        }
    }
    if (m_tick == 0) m_firstFrame = frame;
    else if (m_phase == Phase::Check && frame != m_firstFrame + m_tick) log::warn("Tick {} is frame {}", m_tick, frame);
    auto player = layer->m_player1;
    auto pos = player->getPosition();

    View view;
    view.tick = m_tick;
    view.x = pos.x;
    view.y = pos.y;
    if (m_hasLast) {
        view.dx = pos.x - m_lastX;
        view.dy = pos.y - m_lastY;
    }
    m_lastX = pos.x;
    m_lastY = pos.y;
    m_hasLast = true;
    view.upsideDown = player->m_isUpsideDown;
    view.mini = player->m_vehicleSize < 1.f;
    view.mode = modeOf(player);
    if (layer->m_gameState.m_isDualMode && layer->m_player2) {
        auto second = layer->m_player2;
        float const y = second->getPosition().y;
        view.dual = true;
        view.y2 = y;
        view.dy2 = m_hadSecond ? y - m_lastY2 : 0.f;
        view.upsideDown2 = second->m_isUpsideDown;
        view.mini2 = second->m_vehicleSize < 1.f;
        view.mode2 = modeOf(second);
        m_lastY2 = y;
    }
    m_hadSecond = view.dual;

    auto& best = m_solver.best();
    bool down = false;
    // Everything but the cube has a floor and a ceiling.
    bool const bounded = view.dual || (view.mode != Mode::Cube && view.mode != Mode::Robot);
    if (bounded) {
        view.floorY = layer->getMinPortalY();
        view.ceilY = layer->getMaxPortalY();
    }
    if (!bounded || view.ceilY - view.floorY < 30.f) {
        view.floorY = pos.y - 300.f;
        view.ceilY = pos.y + 300.f;
    }
    if (m_phase == Phase::Search && m_tick >= m_solver.baseTick()) {
        down = m_solver.decide(view);
    } else {
        down = m_tick < static_cast<int>(best.size()) && best[m_tick];
        m_solver.noteReplay(view);
    }
    this->hold(layer, down);
    m_tick++;
}

// Runs one physics step and deals with what happened. False = stop for this frame.
bool Bot::stepOnce(PlayLayer* layer, std::function<void(float)> const& step) {
    if (m_needsRestart) this->restart(layer);
    if (m_phase == Phase::Search && m_tick > m_solver.baseTick() && m_solver.wantsCheckpoint(m_tick)) {
        this->placeCheckpoint(layer);
    }

    layer->m_resumeTimer = 0;
    int const before = m_tick;
    int const progress = static_cast<int>(layer->m_gameState.m_currentProgress);
    step(STEP);
    if (!this->controlling()) return false;
    if (layer->m_levelEndAnimationStarted || layer->m_hasCompletedLevel) m_won = true;

    // Right after a start from 0%, measure how many parts GD splits a tick into.
    if (!m_measured && m_tick <= 2 && layer->m_gameState.m_timeWarp >= 1.f) {
        int const parts = static_cast<int>(layer->m_gameState.m_currentProgress) - progress;
        m_measured = parts >= 1;
        if (parts >= 1 && parts <= 8 && parts != m_partsPerTick) {
            log::info("GD counts {} parts per tick", parts);
            m_partsPerTick = parts;
            m_needsRestart = true;
            return true;
        }
    }
    m_idleSteps = m_tick == before ? m_idleSteps + 1 : 0;
    if (m_idleSteps > 2000 || m_tick > MAX_TICKS) {
        this->stop(layer, "Auto Clear: this level does not seem to end", NotificationIcon::Error);
        return false;
    }

    if (m_won) {
        switch (m_phase) {
            case Phase::Search:
                m_solver.onWin();
                m_resuming = false;
                this->beginPhase(layer, Phase::Check);
                return true;
            case Phase::Check:
                this->saveRun();
                Notification::create(fmt::format("Auto Clear: found a full run! At most {} CPS", m_solver.peakClicks()), NotificationIcon::Success)->show();
                this->beginPhase(layer, Phase::Play);
                return false;
            default:
                this->hold(layer, false);
                m_phase = Phase::Finish;
                return false;
        }
    }
    if (m_dead) {
        if (m_phase == Phase::Search) {
            if (m_tick - 1 > m_solver.bestTick()) m_bestPercent = layer->getCurrentPercent();
            m_solver.onDeath(m_tick - 1);
            m_needsRestart = true;
        } else {
            // The full run went differently than with checkpoints. Keep the part
            // that worked and go on from there.
            log::info("Replay died at tick {}", m_tick - 1);
            m_solver.onReplayDeath(m_tick - 1);
            m_bestPercent = layer->getCurrentPercent();
            // Only give up on checkpoints when the checks stop getting further.
            if (m_tick > m_furthestReplay + 60) {
                m_furthestReplay = m_tick;
                m_failedReplays = 0;
            } else if (!m_resuming && ++m_failedReplays >= 6) {
                m_exact = true;
            }
            if (m_phase == Phase::Play && ++m_failedPlays >= 5) {
                this->stop(layer, "Auto Clear: this level plays differently every time", NotificationIcon::Error);
                return false;
            }
            m_resuming = false;
            this->beginPhase(layer, Phase::Search);
        }
    }
    return true;
}

void Bot::update(PlayLayer* layer, float dt, std::function<void(float)> const& step) {
    if (m_toggle && layer->m_started) {
        m_toggle = false;
        if (this->active()) this->stop(layer, "Auto Clear stopped", NotificationIcon::Info);
        else this->start(layer);
    }
    if (!this->controlling()) {
        if (this->active()) this->updateLabel(layer);
        return step(dt);
    }

    using Clock = std::chrono::steady_clock;
    auto const began = Clock::now();
    auto spent = [&] { return std::chrono::duration<double, std::milli>(Clock::now() - began).count(); };

    if (this->hidden()) {
        double const budget = static_cast<double>(Mod::get()->getSettingValue<int64_t>("search-power"));
        while (this->hidden() && this->stepOnce(layer, step) && spent() < budget) {}
        // Every 20 seconds, in case the game closes.
        if ((m_lastSave += dt) > 20.0) {
            m_lastSave = 0.0;
            this->saveProgress();
        }
    } else {
        m_owedTime += dt * Mod::get()->getSettingValue<double>("playback-speed");
        m_owedTime = std::min(m_owedTime, 0.1); // after a lag spike, do not jump ahead
        while (m_phase == Phase::Play && m_owedTime >= STEP) {
            m_owedTime -= STEP;
            if (!this->stepOnce(layer, step)) break;
        }
    }
    this->updateLabel(layer);
}

void Bot::updateLabel(PlayLayer* layer) {
    if (!m_label) {
        if (!layer->m_uiLayer) return;
        auto size = CCDirector::get()->getWinSize();
        m_label = CCLabelBMFont::create("", "bigFont.fnt");
        m_label->setAnchorPoint({ 0.f, 0.f });
        m_label->setPosition({ 5.f, 5.f });
        m_label->setScale(size.height / 320.f * .3f);
        m_label->setOpacity(190);
        m_label->setID("status-label"_spr);
        layer->m_uiLayer->addChild(m_label, 100);
    }
    m_label->setVisible(this->active());
    if (!this->active()) return;

    std::string text;
    switch (m_phase) {
        case Phase::Search:
            text = fmt::format(
                "Auto Clear {}: {}{}, {}\nTry {}   Now {:.1f}%   Best {:.2f}%   {}\n{}",
                Mod::get()->getVersion().toVString(), m_solver.repairing() ? "fixing a spot that broke" : "learning", m_exact ? " (exact)" : "", m_solver.thinking() ? "thinking ahead" : "guessing", m_solver.tries(), layer->getCurrentPercent(), m_bestPercent,
                m_solver.stuckLevel() ? fmt::format("Hard part, level {} ({} spots)", m_solver.stuckLevel(), m_solver.spotCount()) : "",
                m_summary
            );
            break;
        case Phase::Check: text = fmt::format("Auto Clear: {} {:.0f}%", m_resuming ? "going back to where it was" : "checking the full run", layer->getCurrentPercent()); break;
        case Phase::Play: text = "Auto Clear: playing (progress is not saved)"; break;
        default: text = "Auto Clear: level cleared (progress is not saved)"; break;
    }
    m_label->setString(text.c_str());
}

// Different for every level and every version of it.
std::string const& Bot::levelKey(PlayLayer* layer) {
    if (m_key.empty()) {
        auto level = layer->m_level;
        std::string text = level->m_levelString;
        // The level string can be empty, so mix in a few other things as well.
        text += fmt::format("|{}|{}|{}", level->m_levelID.value(), layer->m_objects->count(), layer->m_levelLength);
        m_key = fmt::format("{:016x}", fingerprint(text));
    }
    return m_key;
}

bool Bot::hasSavedRun(PlayLayer* layer) {
    return asp::fs::exists(Mod::get()->getSaveDir() / runName(this->levelKey(layer)));
}

bool Bot::hasProgress(PlayLayer* layer) {
    auto& key = this->levelKey(layer);
    for (auto& name : { progressName(key), oldRunName(key), oldProgressName(key) }) {
        if (asp::fs::exists(Mod::get()->getSaveDir() / name)) return true;
    }
    return false;
}

bool Bot::deleteSaved(PlayLayer* layer) {
    bool ok = true;
    auto& key = this->levelKey(layer);
    for (auto& name : { runName(key), progressName(key), oldRunName(key), oldProgressName(key) }) {
        auto path = Mod::get()->getSaveDir() / name;
        if (asp::fs::exists(path) && !asp::fs::remove(path)) ok = false;
    }
    return ok;
}

bool Bot::write(std::string const& file) {
    auto res = file::writeString(Mod::get()->getSaveDir() / file, encode(m_solver.toSave(), m_firstFrame));
    if (!res) log::error("Could not save {}", file);
    return static_cast<bool>(res);
}

void Bot::saveRun() {
    if (!this->write(runName(m_key))) return;
    // The finished run replaces the unfinished one.
    auto progress = Mod::get()->getSaveDir() / progressName(m_key);
    if (asp::fs::exists(progress)) (void)asp::fs::remove(progress);
}

void Bot::saveProgress() {
    if (m_phase != Phase::Search || m_solver.bestTick() == m_progressTick || m_solver.best().empty()) return;
    if (this->write(progressName(m_key))) m_progressTick = m_solver.bestTick();
}

void Bot::copyReport(PlayLayer* layer) {
    auto level = layer->m_level;
    std::string text = fmt::format(
        "Auto Clear {} report\nlevel {} ({}) length {:.0f} best {:.2f}% phase {}{}\nwrong loads {} failed checks {} parts {} learning power {}\n{}\n{}",
        Mod::get()->getVersion().toVString(), std::string(level->m_levelName), level->m_levelID.value(), layer->m_levelLength, m_bestPercent,
        static_cast<int>(m_phase), m_exact ? " exact" : "", m_wrongLoads, m_failedReplays, m_partsPerTick,
        Mod::get()->getSettingValue<int64_t>("search-power"), m_summary, m_solver.report() + fmt::format("\nput right {} shifted {} by {} others {} loads off by x {:.3f} y {:.3f} speed {:.3f} fall {:.3f}", m_putRight, m_shifted, m_lastShift, m_strangers, m_worstLoad[0], m_worstLoad[1], m_worstLoad[2], m_worstLoad[3])
    );
    (void)file::writeString(Mod::get()->getSaveDir() / "report.txt", text);
    bool const copied = clipboard::write(text);
    Notification::create(copied ? "Report copied, paste it in the chat" : "Could not copy the report", copied ? NotificationIcon::Success : NotificationIcon::Error)->show();
}

bool Bot::exportMacro(PlayLayer* layer) {
    auto saved = readRun(runName(this->levelKey(layer)));
    if (!saved) return false;

    auto level = layer->m_level;
    MacroInfo info;
    info.levelName = level->m_levelName;
    info.levelId = static_cast<uint32_t>(level->m_levelID.value());
    info.gameVersion = GEODE_COMP_GD_VERSION;
    info.firstFrame = saved->firstFrame + static_cast<int>(Mod::get()->getSettingValue<int64_t>("macro-offset"));
    info.twoPlayer = layer->m_levelSettings->m_twoPlayerMode;

    // Keep only characters that every file system allows.
    std::string name;
    for (unsigned char c : info.levelName) {
        if (std::isalnum(c) || c == ' ' || c == '-' || c == '_') name += static_cast<char>(c);
    }
    while (!name.empty() && name.back() == ' ') name.pop_back();
    if (name.empty()) name = "level";
    if (info.levelId) name += fmt::format(" {}", info.levelId);

    auto folder = Mod::get()->getSaveDir() / "macros";
    if (!file::createDirectoryAll(folder)) return false;
    if (!file::writeString(folder / (name + ".gdr2"), MacroWriter::write(saved->ticks, info))) return false;
    file::openFolder(folder);
    return true;
}
