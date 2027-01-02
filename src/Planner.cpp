#include "Planner.hpp"

#include <cstdio>
#include <unordered_set>

namespace bot {

namespace {
    constexpr float NOWHERE = -1e9f;
    constexpr size_t MOST_STATES = 90, MOST_STATES_ON_GROUND = 160;

    // No ceiling: these die when they hit a block with their head.
    bool walks(Mode m) { return m == Mode::Cube || m == Mode::Robot; }
    // These only listen to a new press, not to a button that is still held.
    bool needsPress(Mode m) { return m == Mode::Ball || m == Mode::Ufo || m == Mode::Swing || m == Mode::Robot || m == Mode::Spider; }
    bool flips(Mode m) { return m == Mode::Ball || m == Mode::Swing; }
}

int Planner::key(Mode mode, bool mini, float dx) {
    return (static_cast<int>(std::lround(std::abs(dx) * 12.f)) * 2 + mini) * 8 + static_cast<int>(mode);
}

void Planner::watchOne(View const& a, View const& b, bool held, bool pressed, int& stoodFor, int& boostFor, int touched, int rideBefore, int rideNow, float above) {
    int const stood = stoodFor;
    // Right after a gravity flip it can stand still for a moment without a floor.
    stoodFor = std::abs(b.dy) < .001f && a.upsideDown == b.upsideDown ? stoodFor + 1 : 0;
    int const boosting = boostFor;
    boostFor = 0;
    if (a.mode != b.mode || a.mini != b.mini) return;
    auto& m = m_moves[key(b.mode, b.mini, b.dx)];
    float const up = a.upsideDown ? -1.f : 1.f;
    float const before = a.dy * up, now = b.dy * up, change = now - before;
    if (std::abs(now) > 12.f) return; // teleported
    // Did a changed click work right away, or does it still do what the last one said?
    if ((a.mode == Mode::Wave || a.mode == Mode::Ship) && held != m_lastHold && a.upsideDown == b.upsideDown && !touched) {
        float const sign = a.mode == Mode::Wave ? now : change;
        if (std::abs(sign) > .002f && std::abs(change) < 12.f) m.lag.add((sign > 0.f) == held ? 0.f : 1.f);
    }
    bool const works = m.lag.value > .5f ? m_lastHold : held; // the click that made this move
    if (a.mode == Mode::Wave) {
        if (std::abs(now) > .2f && (now > 0.f) == works) m.wave[works].add(now);
        return;
    }
    // On a slope: sit there, slide off it, or click on it.
    if (rideBefore || rideNow) {
        if (touched || a.upsideDown != b.upsideDown) return;
        if (rideBefore) {
            auto& ride = m.rides[rideBefore];
            bool const click = a.mode == Mode::Ship ? false : a.mode == Mode::Cube ? held : pressed;
            if (rideNow == rideBefore && !click) {
                ride.above.add(above);
                ride.speed.add(b.dy);
            } else if (!rideNow && !click) {
                ride.launch.add(b.dy);
            } else if (!rideNow && click && now > .5f) {
                ride.jump.add(b.dy);
            }
        }
        return;
    }
    if (walks(a.mode) && std::abs(before) < .001f && std::abs(now) < .001f && !a.upsideDown) m_ground = std::min(m_ground, b.mini ? b.y + 6.f : b.y); // as if it was big

    bool const flipped = a.upsideDown != b.upsideDown;
    // Thrown by an orb (only with a click, and not from the ground) or by a pad.
    if (touched && (touched % 2 == 0 || (held && stood == 0)) && (change > .5f || (flipped && std::abs(change) > .1f))) {
        auto& t = m.throws[touched];
        t.speed.add(now);
        t.flips = flipped;
        return;
    }
    if (touched) return; // too much going on to learn from
    if (a.mode == Mode::Spider && (pressed || flipped)) return; // it just jumps to the other side
    if (walks(a.mode)) {
        // Standing, and now going up: that was the click.
        if (stood > 1 && now > .5f && m_heldFor > 0 && m_heldFor <= 3) {
            m.jump.add(now);
            m.delay.add(static_cast<float>(m_heldFor - 1));
            boostFor = 1;
            return;
        }
        if (stood > 0) return;
    }
    if (a.mode == Mode::Robot && boosting && held) {
        float const fall = m.fall[1].count ? m.fall[1].value : m.fall[0].value;
        if (fall == 0.f || std::abs(now) < .001f) return; // cannot tell yet, or it hit something
        if (change > fall * .5f) {
            m.boost.add(change);
            boostFor = boosting + 1;
            if (m.boostEnd && boostFor > m.boostEnd) m.boostEnd = boostFor;
            return;
        }
        if (boosting > 2) m.boostEnd = boosting;
    }
    bool const clicked = !walks(a.mode) && pressed;
    if (clicked && a.mode != Mode::Ship) {
        if (flips(a.mode) ? flipped : !flipped && change > .3f) m.jump.add(a.mode == Mode::Swing ? change : now);
        return;
    }
    if (flipped && !pressed && std::abs(a.dy) > .3f) m.turn.add(std::clamp(std::abs(b.dy) / std::abs(a.dy), 0.f, 2.f));
    if (flipped || std::abs(change) > .4f || std::abs(now) < .001f || std::abs(before) < .001f) return;
    if (std::abs(change) > .0005f) {
        bool const lifting = a.mode == Mode::Ship && works;
        if (lifting == (change > 0.f)) (lifting ? m.lift : m.fall)[before > 0.f].addUsual(change);
        m.steady = 0;
        // Faster than the limit: then that was not the limit.
        if (now < m.fastestDown - .01f) m.fastestDown = -1e9f;
        if (now > m.fastestUp + .01f) m.fastestUp = 1e9f;
    } else if (std::abs(now) > .3f && ++m.steady >= 3) {
        (now < 0.f ? m.fastestDown : m.fastestUp) = now;
    }
}

void Planner::watch(View const& now, bool lastHold, Thing const* const (&touching)[2], Thing const* const (&slopes)[2]) {
    int rides[2] = {};
    float above[2] = {};
    for (int i = 0; i < 2; i++) if (slopes[i]) {
        View const v = i ? now.second() : now;
        rides[i] = rideKey(*slopes[i], v.upsideDown);
        above[i] = v.y - slopes[i]->surface(v.x);
    }
    if (m_hasLast && now.tick == m_last.tick + 1 && now.dual == m_last.dual) {
        bool const pressed = lastHold && !m_lastHold;
        m_heldFor = lastHold ? m_heldFor + 1 : 0;
        watchOne(m_last, now, lastHold, pressed, m_stoodFor[0], m_boostFor[0], m_lastTouched[0], m_lastRide[0], rides[0], above[0]);
        if (now.dual) watchOne(m_last.second(), now.second(), lastHold, pressed, m_stoodFor[1], m_boostFor[1], m_lastTouched[1], m_lastRide[1], rides[1], above[1]);
    } else {
        m_heldFor = 0;
        m_stoodFor[0] = m_stoodFor[1] = 2;
        m_boostFor[0] = m_boostFor[1] = 0;
    }
    for (int i = 0; i < 2; i++) m_lastRide[i] = rides[i];
    for (int i = 0; i < 2; i++) m_lastTouched[i] = touching[i] ? throwKey(*touching[i]) : 0;
    m_lastHold = lastHold;
    m_last = now;
    m_hasLast = true;
}

bool Planner::knowsOne(View const& v) const {
    return movesOf(v.mode, v.mini, v.dx) != nullptr;
}

Planner::Moves const* Planner::movesOf(Mode mode, bool mini, float dx) const {
    int const wanted = key(mode, mini, dx);
    auto own = m_moves.find(wanted);
    if (own != m_moves.end() && knowsMoves(own->second, mode)) return &own->second;
    if (mode == Mode::Wave) {
        auto [it, fresh] = m_waves.try_emplace(wanted);
        if (fresh) {
            float const speed = std::abs(dx) * (mini ? 2.f : 1.f);
            it->second.wave[0].add(-speed);
            it->second.wave[1].add(speed);
        }
        if (own != m_moves.end()) it->second.lag = own->second.lag;
        return &it->second;
    }
    if (mode == Mode::Spider && own != m_moves.end()) return &own->second;
    Moves const* best = nullptr;
    int distance = 1 << 30;
    for (auto& [k, moves] : m_moves) {
        if (k % 16 != wanted % 16 || !knowsMoves(moves, mode) || std::abs(k - wanted) >= distance) continue;
        distance = std::abs(k - wanted);
        best = &moves;
    }
    if (!best && mode == Mode::Spider) return &m_waves.try_emplace(wanted).first->second;
    return best;
}

bool Planner::knowsMoves(Moves const& m, Mode mode) {
    if (mode == Mode::Wave) return m.wave[0].count && m.wave[1].count;
    if (mode == Mode::Spider) return true; // it can run without ever falling
    bool const falls = m.fall[0].count + m.fall[1].count >= 4;
    if (mode == Mode::Ship) return falls && m.lift[0].count + m.lift[1].count >= 4;
    return falls && m.jump.count >= 1;
}

bool Planner::standsOn(Thing const& t, View const& v) {
    if (!t.slope || t.kind != Kind::Solid || v.mode == Mode::Wave) return false;
    if (v.x < t.minX - 8.f || v.x > t.maxX + 8.f) return false;
    float const size = v.mini ? 9.f : 15.f, above = (v.y - t.surface(v.x)) * static_cast<float>(t.slope);
    return above > size * .7f && above < usualHeight(t, size) + 3.f;
}

bool Planner::knows(View const& v) const { return knowsOne(v) && (!v.dual || knowsOne(v.second())); }

int Planner::plan(View const& view, bool lastHold, int heldFor, std::vector<Thing> const& around, Style style, std::mt19937& rng, std::vector<uint8_t>& out, std::vector<float>* heights, bool* offRoute) const {
    out.clear();
    int const bodies = view.dual ? 2 : 1;
    View const views[2] = { view, view.dual ? view.second() : view };
    Moves const* moves[2];
    for (int i = 0; i < 2; i++) {
        moves[i] = movesOf(views[i].mode, views[i].mini, views[i].dx);
        if (!moves[i]) return 0;
    }
    auto either = [](Seen const (&s)[2], bool rising) { return s[rising].count ? s[rising].value : s[!rising].value; };
    auto random = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };

    bool const flying = isFlying(view.mode) || (view.dual && isFlying(view.mode2));
    int const step = flying ? std::max(1, style.step) : 1;
    int const horizon = style.horizon / step * step;

    // The gates ahead, and the heights where the level is going on.
    struct GateAhead { int id; float end; Mode mode; };
    std::vector<GateAhead> gates;
    float top = -1e9f, bottom = 1e9f;
    for (auto& t : around) {
        if (t.maxX >= view.x && t.kind != Kind::Hazard) { top = std::max(top, t.maxY); bottom = std::min(bottom, t.minY); }
        if (t.gate < 0 || t.maxX < view.x) continue;
        auto same = std::find_if(gates.begin(), gates.end(), [&](GateAhead const& g) { return g.id == t.gate; });
        if (same == gates.end()) gates.push_back({ t.gate, t.maxX, t.toMode });
        else same->end = std::max(same->end, t.maxX);
    }

    // What the player can touch at every tick, so each path only looks at those.
    std::vector<std::vector<int>> touching(horizon);
    std::vector<Thing> things = around;
    for (int i = 0; i < static_cast<int>(things.size()); i++) {
        auto& t = things[i];
        for (int k = 0; k < horizon; k++) {
            float const x = view.x + view.dx * static_cast<float>(k + 1), moved = t.vx * static_cast<float>(k + 1);
            if (t.maxX + moved >= x - 19.f && t.minX + moved <= x + 19.f) touching[k].push_back(i);
        }
    }

    // 0 = alive, 1 = dead, 2 = something happens here that it cannot predict
    auto movesFor = [&](Mode mode, bool mini) -> Moves const* {
        return movesOf(mode, mini, view.dx);
    };
    auto move = [&](Body& b, bool hold, bool press, int k, bool before) {
        auto& m = *b.moves;
        if ((b.mode == Mode::Wave || b.mode == Mode::Ship) && m.lag.value > .5f) hold = before;
        float up = b.flip ? -1.f : 1.f;
        float dy = b.dy * up;
        bool click = needsPress(b.mode) ? press && (b.ground || (b.mode != Mode::Ball && b.mode != Mode::Robot && b.mode != Mode::Spider)) : hold && b.ground;
        // Still held when it lands: it is not clear what happens then, so let go in time.
        if (b.mode == Mode::Robot && b.ground && hold && !press && before && !b.wait) return 1;
        if (walks(b.mode)) {
            if (b.wait > 0) click = --b.wait == 0;
            else if (click) {
                b.wait = static_cast<int>(std::lround(m.delay.value));
                click = b.wait == 0;
            }
        }
        Moves::Throw const* thrower = nullptr;
        if (b.thrown) {
            thrower = &m.throws.at(throwKey(things[b.thrownBy]));
            b.thrown = false;
            b.wait = 0;
        }
        Moves::Ride const* ride = nullptr;
        if (b.ride) {
            auto it = m.rides.find(b.ride);
            if (it != m.rides.end()) ride = &it->second;
        }
        bool const boosting = b.boost > 0 && hold && !thrower && (!m.boostEnd || b.boost < m.boostEnd);
        b.boost = boosting ? b.boost + 1 : 0;
        bool const across = click && b.mode == Mode::Spider;
        if (across) { dy = 0.f; click = false; }
        if (thrower) {
            dy = thrower->speed.value;
            if (thrower->flips) b.flip = !b.flip;
        }
        else if (b.mode == Mode::Wave) dy = m.wave[hold].value;
        else if (b.mode == Mode::Ship) dy += hold ? either(m.lift, dy > 0.f) : either(m.fall, dy > 0.f);
        else if (across) {}
        else if (boosting) dy += m.boost.value;
        else if (click) {
            if (b.mode == Mode::Robot) b.boost = hold; // let go too soon and it stays a tiny hop
            // A jump from a slope is as high as a normal one plus the slope's own speed.
            if (b.ride && b.mode == Mode::Cube) dy = ride && ride->jump.count ? ride->jump.value * up : m.jump.value + std::max(dy, 0.f);
            else dy = b.mode == Mode::Swing ? dy + m.jump.value : m.jump.value;
            if (flips(b.mode)) b.flip = !b.flip; // the speed was learned in the old direction
        } else dy += either(m.fall, dy > 0.f);
        if (b.mode != Mode::Wave && !thrower && !b.ride) dy = std::clamp(dy, m.fastestDown, std::max(m.fastestUp, m.jump.value));

        float const oldY = b.y;
        int const wasOn = b.ride;
        b.dy = dy * up;
        b.y += b.dy;
        if (across) {
            // Straight to the nearest block on the other side.
            float const half = b.mini ? 9.f : 15.f, here = view.x + view.dx * static_cast<float>(k + 1);
            float to = up > 0.f ? b.ceil : b.floor;
            for (int i : touching[k]) {
                auto& t = things[i];
                if (t.kind != Kind::Solid || t.minX > here + half || t.maxX < here - half) continue;
                if (up > 0.f && t.minY >= b.y) to = std::min(to, t.minY);
                if (up < 0.f && t.maxY <= b.y) to = std::max(to, t.maxY);
            }
            b.y = to - half * up;
            b.flip = !b.flip;
        }
        b.ground = false;
        b.ride = 0;
        up = b.flip ? -1.f : 1.f;
        bool const wave = b.mode == Mode::Wave;
        float const body = b.mini ? 9.f : 15.f, size = wave ? body / 3.f : body;
        auto land = [&](float y) { b.y = y; b.dy = 0.f; b.ground = true; };
        if (walks(b.mode)) {
            if (m_ground < 1e8f && b.y < m_ground - 15.f + body) land(m_ground - 15.f + body);
        } else {
            if (b.y < b.floor + body) land(b.floor + body);
            if (b.y > b.ceil - body) land(b.ceil - body);
        }

        float const x = view.x + view.dx * static_cast<float>(k + 1), time = static_cast<float>(k + 1);
        int result = 0;
        for (int i : touching[k]) {
            auto& t = things[i];
            float const mx = t.vx * time, my = t.vy * time;
            if (t.slope && t.kind == Kind::Solid && !wave) {
                float const at = x - mx;
                if (at < t.minX || at > t.maxX) {
                    // Next to it: only the high side is a wall.
                    if (t.hits(at, b.y - my, size - 4.f, size - 4.f) && !wasOn) return 1;
                    continue;
                }
                int const which = rideKey(t, b.flip);
                auto it = m.rides.find(which);
                float const side = static_cast<float>(t.slope);
                float const above = it != m.rides.end() && it->second.above.count ? it->second.above.value * side : usualHeight(t, body);
                float const surface = t.surface(at) + my, height = (b.y - surface) * side;
                bool const climbing = rise(t) * view.dx * side > 0.f;
                // Going down it stays on; otherwise it has to touch it.
                if (height > above + (wasOn == which && !climbing && !isFlying(b.mode) ? 2.f : 0.f)) continue;
                if ((oldY - surface) * side < above - 14.f) { // far inside
                    if (t.hits(at, b.y - my, size - 4.f, size - 4.f)) return 1;
                    continue;
                }
                if (b.mode == Mode::Cube && side != up) return 1; // hits its head
                if (wasOn != which && (b.dy * side > std::abs(rise(t) * view.dx) + .4f)) continue; // jumping off it
                b.y = surface + above * side;
                b.dy = it != m.rides.end() && it->second.speed.count ? it->second.speed.value : rise(t) * view.dx;
                b.ground = side == up || b.mode != Mode::Cube;
                b.ride = which;
                continue;
            }
            float extra = t.kind == Kind::Hazard || (wave && t.kind == Kind::Solid) ? style.margin : 0.f;
            if (!t.hits(x - mx, b.y - my, size + extra * .5f, size + extra)) continue;
            float const low = t.minY + my, high = t.maxY + my;
            switch (t.kind) {
                case Kind::Hazard: return 1;
                case Kind::Solid:
                    if (wave) return 1;
                    if (wasOn && high <= b.y + 2.f && up > 0.f) break; // sliding from a slope onto the next block
                    if (oldY - size >= high - 9.f - std::abs(t.vy) && (up > 0.f || !walks(b.mode))) land(high + size);
                    else if (oldY + size <= low + 9.f + std::abs(t.vy) && (up < 0.f || !walks(b.mode))) land(low - size);
                    else return 1;
                    break;
                case Kind::Orb:
                case Kind::Pad: {
                    if (b.thrownBy == i || (t.kind == Kind::Orb && (!press || b.wait))) break;
                    auto known = m.throws.find(throwKey(t));
                    if (known == m.throws.end()) { result = 2; break; } // never tried this one: find out
                    b.thrownBy = i;
                    b.thrown = true;
                    break;
                }
                case Kind::Portal: {
                    if (b.passed == i) break;
                    b.passed = i;
                    bool const flip = t.effect == Effect::FlipOn ? true : t.effect == Effect::FlipOff ? false : t.effect == Effect::FlipSwap ? !b.flip : b.flip;
                    if (flip != b.flip) {
                        b.flip = flip;
                        b.dy *= m.turn.count ? m.turn.value : .5f;
                        b.ground = false;
                    }
                    Mode const mode = t.effect == Effect::ToMode ? t.toMode : b.mode;
                    bool const mini = t.effect == Effect::ToMini ? true : t.effect == Effect::ToBig ? false : b.mini;
                    if (mode != b.mode || mini != b.mini) {
                        auto next = movesFor(mode, mini);
                        if (!next) { result = 2; break; } // never played like that yet
                        if (mode != b.mode) { b.floor = -1e9f; b.ceil = 1e9f; } // these change with the portal
                        b.mode = mode;
                        b.mini = mini;
                        b.moves = next;
                        b.ground = false;
                        b.wait = 0;
                        return result; // the rest of this tick would still use the old numbers
                    }
                    if (t.effect == Effect::Unknown) result = 2;
                    break;
                }
            }
        }
        if (wasOn && !b.ride && !b.ground && !click && !thrower && !isFlying(b.mode)) {
            auto left = m.rides.find(wasOn);
            if (left != m.rides.end() && left->second.launch.count) b.dy = left->second.launch.value;
        }
        return result;
    };

    std::vector<std::vector<State>> layers(1);
    State first{};
    for (int i = 0; i < 2; i++) {
        auto& v = views[i];
        first.body[i] = { v.y, v.dy, v.upsideDown, (std::abs(v.dy) < .001f && m_stoodFor[i] > 0) || m_lastRide[i], 0, -1, false, -1, m_lastRide[i], v.mode, v.mini, moves[i], v.floorY, v.ceilY };
        if (v.mode == Mode::Robot && lastHold) {
            // In the middle of a jump, or the click is still on its way.
            first.body[i].boost = m_boostFor[i];
            int const delay = static_cast<int>(std::lround(moves[i]->delay.value));
            if (first.body[i].ground && heldFor <= delay) first.body[i].wait = delay - heldFor + 1;
        }
        // Already inside a portal or on a pad: that one is used up.
        for (int k = 0; k < static_cast<int>(things.size()); k++) {
            if (things[k].kind == Kind::Portal && things[k].hits(v.x, v.y, 15.f, 15.f)) first.body[i].passed = k;
        }
    }
    first.held = lastHold;
    first.since = heldFor;
    first.from = -1;
    layers[0].push_back(first);

    int lived = 0; // ticks
    for (int k = 0; k < horizon; k += step) {
        std::vector<State> next;
        std::unordered_set<uint64_t> seen;
        auto& now = layers.back();
        for (int i = 0; i < static_cast<int>(now.size()); i++) {
            for (int h = 0; h < 2; h++) {
                State s = now[i];
                s.from = i;
                s.hold = static_cast<uint8_t>(h);
                if (s.done) {
                    if (h) continue;
                    next.push_back(s);
                    continue;
                }
                bool const press = h && !s.held;
                bool const keeps = (h != 0) == s.held;
                bool const early = s.since < style.gap; // too soon to change again
                if (early && !keeps) continue;
                // Clicking in the middle of a jump does nothing, so do not think about it.
                bool useful = !h || flying || early;
                for (int b = 0; b < bodies && !useful; b++) useful = s.body[b].boost > 0 || (s.body[b].mode == Mode::Robot && s.body[b].wait);
                for (int b = 0; b < bodies && !useful; b++) useful = s.body[b].ground && !s.body[b].wait;
                if (!useful && press) for (int t : touching[k]) useful |= things[t].kind == Kind::Orb;
                if (!useful) continue;

                int result = 0;
                for (int t = 0; t < step && !result; t++) {
                    for (int b = 0; b < bodies; b++) {
                        int const r = move(s.body[b], h, press && t == 0, k + t, t == 0 ? s.held : h != 0);
                        if (r == 1) { result = 1; break; }
                        result = std::max(result, r);
                    }
                }
                if (result == 1) continue;
                s.done = result == 2;
                s.clicks += press;
                for (int b = 0; b < bodies; b++) {
                    if (s.body[b].thrownBy != now[i].body[b].thrownBy) s.used++;
                    if (s.body[b].passed != now[i].body[b].passed) s.used++;
                }
                // Past a gamemode portal without the gamemode: that is not the way.
                for (auto& gate : gates) {
                    float const from = view.x + view.dx * static_cast<float>(k), to = from + view.dx * static_cast<float>(step);
                    float const end = gate.end + 16.f;
                    if (from < end && to >= end && !s.done && s.body[0].mode != gate.mode && (bodies == 1 || s.body[1].mode != gate.mode)) s.missed++;
                }
                s.held = h;
                s.since = keeps ? std::min(s.since + step, 1000) : step;
                uint64_t code = (s.done ? 1 : 0) + static_cast<unsigned>(std::min(s.missed, 3)) * 2u;
                for (int b = 0; b < bodies; b++) {
                    auto& at = s.body[b];
                    code = code * 1000003u + static_cast<uint64_t>(static_cast<int64_t>(std::floor(at.y / (style.fine ? .75f : flying ? 3.f : at.mode == Mode::Robot ? 1.5f : .5f))) + 4096);
                    code = code * 4099u + static_cast<uint64_t>(static_cast<int64_t>(std::floor(at.dy / (style.fine ? .03f : flying ? .12f : at.mode == Mode::Robot ? .06f : .02f))) + 1024);
                    code = code * 16u + at.flip * 8u + at.ground * 4u + static_cast<unsigned>(at.wait & 3);
                    code = code * 2u + at.thrown;
                    code = code * 16u + static_cast<unsigned>(at.mode) * 2u + at.mini;
                    code = code * 2u + (at.ride != 0);
                    if (at.mode == Mode::Robot) code = code * 257u + static_cast<unsigned>(std::min((at.boost + 2) / 3, 250));
                }
                code = code * 2u + (h && (!(view.mode == Mode::Ship || view.mode == Mode::Wave) || moves[0]->lag.value > .5f));
                if (style.gap > 1) code = code * 8u + static_cast<unsigned>(std::min(s.since, style.gap) * 3 / style.gap) * 2u + s.held;
                if (seen.insert(code).second) next.push_back(s);
            }
        }
        if (next.empty()) break;
        if (size_t const most = flying && !style.fine && style.gap <= 1 ? MOST_STATES : MOST_STATES_ON_GROUND; next.size() > most) {
            std::shuffle(next.begin(), next.end(), rng);
            if (!gates.empty()) std::stable_partition(next.begin(), next.end(), [](State const& s) { return s.missed == 0; });
            next.resize(most);
        }
        layers.push_back(std::move(next));
        lived = k + step;
    }
    if (lived == 0) return 0;

    // Of the paths that got furthest, take a calm one.
    auto& last = layers.back();
    int pick = 0;
    for (int i = 0; i < static_cast<int>(last.size()); i++) {
        auto& s = last[i];
        s.value = -static_cast<float>(s.clicks) * (style.gap > 1 || style.fewClicks ? 1.5f : .4f) - std::abs(s.body[0].dy) * (flying ? .5f : 0.f) + (s.body[0].ground && !flying ? .5f : 0.f) + random(0.f, 6.f) * style.noise;
        // The right way matters more than an easy way. Orbs, pads and portals are usually part of it,
        // and far above or below everything else there is no level.
        s.value -= static_cast<float>(s.missed) * 100.f;
        s.value += static_cast<float>(std::min(s.used, 4)) * 1.2f;
        if (top > -1e8f) s.value -= std::clamp(std::max(s.body[0].y - top - 60.f, bottom - 60.f - s.body[0].y) * .1f, 0.f, 20.f);
        if (s.value > last[pick].value) pick = i;
    }
    // On the ground, one jump can be the very last moment before falling off. Take one that
    // also works a little earlier and later, so tiny differences do not break the run.
    if (!flying && last.size() > 1) {
        std::vector<int> order(last.size());
        for (int i = 0; i < static_cast<int>(order.size()); i++) order[i] = i;
        std::sort(order.begin(), order.end(), [&](int a, int b) { return last[a].value > last[b].value; });
        std::vector<uint8_t> clicks(lived);
        int bestSafe = -1;
        for (int n = 0; n < static_cast<int>(std::min<size_t>(order.size(), 24)); n++) {
            if (last[order[n]].missed > last[order[0]].missed) continue;
            for (int layer = static_cast<int>(layers.size()) - 1, at = order[n]; layer > 0; layer--) {
                clicks[layer - 1] = layers[layer][at].hold;
                at = layers[layer][at].from;
            }
            int safe = 0;
            for (int shift : { -3, -2, -1, 1, 2, 3 }) {
                State s = layers[0][0];
                bool alive = true;
                for (int k = 0; k < lived * 4 / 5 && alive && !s.done; k++) {
                    int const from = k - shift;
                    bool const h = from < 0 ? lastHold : from < lived ? clicks[from] != 0 : false;
                    for (int b = 0; b < bodies && alive; b++) {
                        int const what = move(s.body[b], h, h && !s.held, k, s.held);
                        alive = what != 1;
                        if (what == 2) s.done = true;
                    }
                    s.held = h;
                }
                safe += alive ? (std::abs(shift) == 1 ? 3 : std::abs(shift) == 2 ? 2 : 1) : 0;
            }
            if (safe > bestSafe) {
                bestSafe = safe;
                pick = order[n];
                if (safe == 12) break;
            }
        }
    }
    if (offRoute) *offRoute = last[pick].missed > 0;
    out.assign(lived, 0);
    if (heights) heights->assign(lived, NOWHERE);
    for (int layer = static_cast<int>(layers.size()) - 1; layer > 0; layer--) {
        auto& s = layers[layer][pick];
        std::fill_n(out.begin() + (layer - 1) * step, step, s.done && layers[layer - 1][s.from].done ? uint8_t(0) : s.hold);
        if (heights && !s.done) (*heights)[layer * step - 1] = s.body[0].y;
        pick = s.from;
    }
    return lived;
}

std::string Planner::describe(View const& v) const {
    auto it = m_moves.find(key(v.mode, v.mini, v.dx));
    if (it == m_moves.end()) return "nothing learned";
    auto& m = it->second;
    char text[400];
    std::snprintf(text, sizeof(text),
        "fall %.4f/%.4f (%d/%d) lift %.4f/%.4f (%d/%d) jump %.3f (%d) delay %.2f wave %.3f/%.3f (%d/%d) lag %.2f (%d) limits %.2f..%.2f ground %.1f throws %d slopes %d turn %.2f boost %.4f for %d",
        m.fall[0].value, m.fall[1].value, m.fall[0].count, m.fall[1].count, m.lift[0].value, m.lift[1].value, m.lift[0].count, m.lift[1].count,
        m.jump.value, m.jump.count, m.delay.value, m.wave[0].value, m.wave[1].value, m.wave[0].count, m.wave[1].count,
        m.lag.value, m.lag.count, m.fastestDown, m.fastestUp, m_ground, static_cast<int>(m.throws.size()), static_cast<int>(m.rides.size()), m.turn.value, m.boost.value, m.boostEnd);
    return text;
}

}
