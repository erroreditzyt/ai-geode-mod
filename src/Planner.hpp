#pragma once
// The bot's common sense. It watches how the player really moves (how high a jump
// is, how fast a ship climbs), and uses that to think a second ahead: which clicks
// get past the things in front? The game still decides what really happens, so a
// wrong idea only costs one try.
#include "LevelMap.hpp"
#include "View.hpp"

#include <cstdint>
#include <map>
#include <random>
#include <vector>

namespace bot {

class Planner {
public:
    struct Style {
        int horizon = 110;   // how many ticks to think ahead
        int step = 4;        // ticks between decisions while flying
        float margin = 4.f;  // distance to keep from spikes and walls
        bool fine = false;   // tell apart paths that are very close together
        float noise = .5f;   // how often to prefer another path that also works
    };

    void reset() { *this = Planner(); }
    // Start of a try: the last view does not belong to this one.
    void newTry() { m_hasLast = false; }
    // Learns from what the last click did.
    // `touching` is the orb or pad each player is at right now, if any.
    void watch(View const& now, bool lastHold, Thing const* const (&touching)[2]);
    bool knows(View const& view) const;

    // Fills `out` with one hold/release per tick. Returns how many ticks it thinks
    // they survive; `horizon` means all of them.
    int plan(View const& view, bool lastHold, std::vector<Thing> const& around, Style style, std::mt19937& rng, std::vector<uint8_t>& out) const;

private:
    // One learned number: an average that needs a few looks before it counts.
    struct Seen {
        float value = 0.f;
        int count = 0;
        void add(float v) {
            count = std::min(count + 1, 40);
            value += (v - value) / static_cast<float>(count);
        }
    };
    // Everything is stored as if gravity pulls down.
    struct Moves {
        Seen fall[2], lift[2]; // change of speed per tick: released / held, each while sinking and rising
        Seen jump;             // speed right after a click
        Seen delay;            // ticks between clicking on the ground and moving
        Seen wave[2];          // speed of the wave: released / held
        float fastestDown = -.5f, fastestUp = .5f;
        struct Throw { Seen speed; bool flips = false; };
        std::map<int, Throw> throws; // what each kind of orb and pad does
    };
    struct Body {
        float y, dy;
        bool flip, ground;
        int wait; // ticks until the click does something, 0 = nothing waiting
        int thrownBy; // orb or pad that was just used, -1 = none
        bool thrown;  // it takes effect on the next tick
    };
    struct State {
        Body body[2];
        bool held;
        bool done;   // reached something it cannot predict, like a portal
        int from;    // state it came from
        uint8_t hold;
        int clicks;
        float value;
    };

    std::map<int, Moves> m_moves;
    float m_ground = 1e9f; // lowest place the player stood on
    View m_last;
    bool m_hasLast = false, m_lastHold = false;
    int m_heldFor = 0, m_stoodFor[2] = {}; // in ticks
    int m_lastTouched[2] = {}; // orb or pad at the last view, 0 = none

    static int key(Mode mode, bool mini, float dx);
    void watchOne(View const& before, View const& now, bool held, bool pressed, int& stoodFor, int touched);
    static int throwKey(Thing const& thing) { return thing.type * 2 + (thing.kind == Kind::Pad) + 1; }
    bool knowsOne(View const& view) const;
};

}
