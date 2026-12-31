#include "Planner.hpp"

#include <cstdio>
#include <unordered_set>

namespace bot {

namespace {
    constexpr float NOWHERE = -1e9f;
    constexpr size_t MOST_STATES = 90, MOST_STATES_ON_GROUND = 160;

    bool plannable(Mode m) { return m != Mode::Robot && m != Mode::Spider; }
    // These only listen to a new press, not to a button that is still held.
    bool needsPress(Mode m) { return m == Mode::Ball || m == Mode::Ufo || m == Mode::Swing; }
    bool flips(Mode m) { return m == Mode::Ball || m == Mode::Swing; }
}

int Planner::key(Mode mode, bool mini, float dx) {
    return (static_cast<int>(std::lround(std::abs(dx) * 12.f)) * 2 + mini) * 8 + static_cast<int>(mode);
}

void Planner::watchOne(View const& a, View const& b, bool held, bool pressed, int& stoodFor, int touched) {
    int const stood = stoodFor;
    // Right after a gravity flip it can stand still for a moment without a floor.
    stoodFor = std::abs(b.dy) < .001f && a.upsideDown == b.upsideDown ? stoodFor + 1 : 0;
    if (a.mode != b.mode || a.mini != b.mini || !plannable(a.mode)) return;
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
    if (a.mode == Mode::Cube && std::abs(before) < .001f && std::abs(now) < .001f && !a.upsideDown) m_ground = std::min(m_ground, b.y);

    bool const flipped = a.upsideDown != b.upsideDown;
    // Thrown by an orb (only with a click, and not from the ground) or by a pad.
    if (touched && (touched % 2 == 0 || (held && stood == 0)) && (change > .5f || (flipped && std::abs(change) > .1f))) {
        auto& t = m.throws[touched];
        t.speed.add(now);
        t.flips = flipped;
        return;
    }
    if (touched) return; // too much going on to learn from
    if (a.mode == Mode::Cube) {
        // Standing, and now going up: that was the click.
        if (stood > 1 && now > .5f && m_heldFor > 0 && m_heldFor <= 3) {
            m.jump.add(now);
            m.delay.add(static_cast<float>(m_heldFor - 1));
            return;
        }
        if (stood > 0) return;
    }
    bool const clicked = a.mode != Mode::Cube && pressed;
    if (clicked && a.mode != Mode::Ship) {
        if (flips(a.mode) ? flipped : !flipped && change > .3f) m.jump.add(a.mode == Mode::Swing ? change : now);
        return;
    }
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

void Planner::watch(View const& now, bool lastHold, Thing const* const (&touching)[2]) {
    if (m_hasLast && now.tick == m_last.tick + 1 && now.dual == m_last.dual) {
        bool const pressed = lastHold && !m_lastHold;
        m_heldFor = lastHold ? m_heldFor + 1 : 0;
        watchOne(m_last, now, lastHold, pressed, m_stoodFor[0], m_lastTouched[0]);
        if (now.dual) watchOne(m_last.second(), now.second(), lastHold, pressed, m_stoodFor[1], m_lastTouched[1]);
    } else {
        m_heldFor = 0;
        m_stoodFor[0] = m_stoodFor[1] = 2;
    }
    for (int i = 0; i < 2; i++) m_lastTouched[i] = touching[i] ? throwKey(*touching[i]) : 0;
    m_lastHold = lastHold;
    m_last = now;
    m_hasLast = true;
}

bool Planner::knowsOne(View const& v) const {
    if (!plannable(v.mode)) return false;
    auto it = m_moves.find(key(v.mode, v.mini, v.dx));
    if (it == m_moves.end()) return false;
    auto& m = it->second;
    if (v.mode == Mode::Wave) return m.wave[0].count && m.wave[1].count;
    bool const falls = m.fall[0].count + m.fall[1].count >= 4;
    if (v.mode == Mode::Ship) return falls && m.lift[0].count + m.lift[1].count >= 4;
    return falls && m.jump.count >= 1;
}

bool Planner::knows(View const& v) const { return knowsOne(v) && (!v.dual || knowsOne(v.second())); }

int Planner::plan(View const& view, bool lastHold, std::vector<Thing> const& around, Style style, std::mt19937& rng, std::vector<uint8_t>& out, std::vector<float>* heights) const {
    out.clear();
    int const bodies = view.dual ? 2 : 1;
    View const views[2] = { view, view.dual ? view.second() : view };
    Moves const* moves[2];
    for (int i = 0; i < 2; i++) {
        auto it = m_moves.find(key(views[i].mode, views[i].mini, views[i].dx));
        if (it == m_moves.end()) return 0;
        moves[i] = &it->second;
    }
    auto either = [](Seen const (&s)[2], bool rising) { return s[rising].count ? s[rising].value : s[!rising].value; };
    auto random = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };

    bool const flying = isFlying(view.mode) || (view.dual && isFlying(view.mode2));
    int const step = flying ? std::max(1, style.step) : 1;
    int const horizon = style.horizon / step * step;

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
    auto move = [&](Body& b, int which, bool hold, bool press, int k, bool before) {
        auto& v = views[which];
        auto& m = *moves[which];
        if ((v.mode == Mode::Wave || v.mode == Mode::Ship) && m.lag.value > .5f) hold = before;
        float up = b.flip ? -1.f : 1.f;
        float dy = b.dy * up;
        bool click = needsPress(v.mode) ? press && (b.ground || v.mode != Mode::Ball) : hold && b.ground;
        if (v.mode == Mode::Cube) {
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
        if (thrower) {
            dy = thrower->speed.value;
            if (thrower->flips) b.flip = !b.flip;
        }
        else if (v.mode == Mode::Wave) dy = m.wave[hold].value;
        else if (v.mode == Mode::Ship) dy += hold ? either(m.lift, dy > 0.f) : either(m.fall, dy > 0.f);
        else if (click) {
            dy = v.mode == Mode::Swing ? dy + m.jump.value : m.jump.value;
            if (flips(v.mode)) b.flip = !b.flip; // the speed was learned in the old direction
        } else dy += either(m.fall, dy > 0.f);
        if (v.mode != Mode::Wave && !thrower) dy = std::clamp(dy, m.fastestDown, std::max(m.fastestUp, m.jump.value));

        float const oldY = b.y;
        b.dy = dy * up;
        b.y += b.dy;
        b.ground = false;
        up = b.flip ? -1.f : 1.f;
        bool const wave = v.mode == Mode::Wave;
        float const body = v.mini ? 9.f : 15.f, size = wave ? body / 3.f : body;
        auto land = [&](float y) { b.y = y; b.dy = 0.f; b.ground = true; };
        if (v.mode == Mode::Cube) {
            if (m_ground < 1e8f && b.y < m_ground) land(m_ground);
        } else {
            if (b.y < v.floorY + body) land(v.floorY + body);
            if (b.y > v.ceilY - body) land(v.ceilY - body);
        }

        float const x = view.x + view.dx * static_cast<float>(k + 1), time = static_cast<float>(k + 1);
        int result = 0;
        for (int i : touching[k]) {
            auto& t = things[i];
            float const mx = t.vx * time, my = t.vy * time;
            float extra = t.kind == Kind::Hazard || (wave && t.kind == Kind::Solid) ? style.margin : 0.f;
            if (!t.hits(x - mx, b.y - my, size + extra * .5f, size + extra)) continue;
            float const low = t.minY + my, high = t.maxY + my;
            switch (t.kind) {
                case Kind::Hazard: return 1;
                case Kind::Solid:
                    if (wave) return 1;
                    if (t.slope && (t.slope > 0) == (up > 0.f || (v.mode != Mode::Cube && oldY > t.midY() + my))) {
                        float const l = t.surface(x - mx - size), r = t.surface(x - mx + size);
                        if (t.slope > 0) land(std::max(l, r) + my + size);
                        else land(std::min(l, r) + my - size);
                        break;
                    }
                    if (oldY - size >= high - 9.f - std::abs(t.vy) && (up > 0.f || v.mode != Mode::Cube)) land(high + size);
                    else if (oldY + size <= low + 9.f + std::abs(t.vy) && (up < 0.f || v.mode != Mode::Cube)) land(low - size);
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
                case Kind::Portal: result = 2; break;
            }
        }
        return result;
    };

    std::vector<std::vector<State>> layers(1);
    State first{};
    for (int i = 0; i < 2; i++) first.body[i] = { views[i].y, views[i].dy, views[i].upsideDown, std::abs(views[i].dy) < .001f && m_stoodFor[i] > 0, 0, -1, false };
    first.held = lastHold;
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
                // Clicking in the middle of a jump does nothing, so do not think about it.
                bool useful = !h || flying;
                for (int b = 0; b < bodies && !useful; b++) useful = s.body[b].ground && !s.body[b].wait;
                if (!useful && press) for (int t : touching[k]) useful |= things[t].kind == Kind::Orb;
                if (!useful) continue;

                int result = 0;
                for (int t = 0; t < step && !result; t++) {
                    for (int b = 0; b < bodies; b++) {
                        int const r = move(s.body[b], b, h, press && t == 0, k + t, t == 0 ? s.held : h != 0);
                        if (r == 1) { result = 1; break; }
                        result = std::max(result, r);
                    }
                }
                if (result == 1) continue;
                s.done = result == 2;
                s.clicks += press;
                s.held = h;
                uint64_t code = s.done ? 1 : 0;
                for (int b = 0; b < bodies; b++) {
                    auto& at = s.body[b];
                    code = code * 1000003u + static_cast<uint64_t>(static_cast<int64_t>(std::floor(at.y / (style.fine ? .75f : flying ? 3.f : .5f))) + 4096);
                    code = code * 4099u + static_cast<uint64_t>(static_cast<int64_t>(std::floor(at.dy / (style.fine ? .03f : flying ? .12f : .02f))) + 1024);
                    code = code * 16u + at.flip * 8u + at.ground * 4u + static_cast<unsigned>(at.wait & 3);
                    code = code * 2u + at.thrown;
                }
                code = code * 2u + (h && (!(view.mode == Mode::Ship || view.mode == Mode::Wave) || moves[0]->lag.value > .5f));
                if (seen.insert(code).second) next.push_back(s);
            }
        }
        if (next.empty()) break;
        if (size_t const most = flying && !style.fine ? MOST_STATES : MOST_STATES_ON_GROUND; next.size() > most) {
            std::shuffle(next.begin(), next.end(), rng);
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
        s.value = -static_cast<float>(s.clicks) * .4f - std::abs(s.body[0].dy) * (flying ? .5f : 0.f) + (s.body[0].ground && !flying ? .5f : 0.f) + random(0.f, 6.f) * style.noise;
        if (s.value > last[pick].value) pick = i;
    }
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
        "fall %.4f/%.4f (%d/%d) lift %.4f/%.4f (%d/%d) jump %.3f (%d) delay %.2f wave %.3f/%.3f (%d/%d) lag %.2f (%d) limits %.2f..%.2f ground %.1f throws %d",
        m.fall[0].value, m.fall[1].value, m.fall[0].count, m.fall[1].count, m.lift[0].value, m.lift[1].value, m.lift[0].count, m.lift[1].count,
        m.jump.value, m.jump.count, m.delay.value, m.wave[0].value, m.wave[1].value, m.wave[0].count, m.wave[1].count,
        m.lag.value, m.lag.count, m.fastestDown, m.fastestUp, m_ground, static_cast<int>(m.throws.size()));
    return text;
}

}
