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
#include <string>
#include <vector>

namespace bot {

class Planner {
public:
    struct Style {
        int horizon = 110;   // how many ticks to think ahead
        int step = 4;        // ticks between decisions while flying
        float margin = 4.f;  // distance to keep from spikes and walls
        int gap = 1;         // shortest hold and shortest pause, in ticks. Longer = calmer clicks
        bool fewClicks = false; // of the paths that work, take one with few clicks
        bool fine = false;   // tell apart paths that are very close together
        float noise = .5f;   // how often to prefer another path that also works
    };

    void reset() { *this = Planner(); }
    // Start of a try: the last view does not belong to this one.
    void newTry() { m_hasLast = false; }
    // Learns from what the last click did.
    // `touching` is the orb or pad each player is at right now, if any.
    // `slopes` is the slope it is on, the same way.
    void watch(View const& now, bool lastHold, Thing const* const (&touching)[2], Thing const* const (&slopes)[2]);
    // The slope from this list the player stands on (or hangs under), if any.
    static bool standsOn(Thing const& slope, View const& view);
    bool knows(View const& view) const;

    // Fills `out` with one hold/release per tick. Returns how many ticks it thinks
    // they survive; `horizon` means all of them.
    int plan(View const& view, bool lastHold, int heldFor, std::vector<Thing> const& around, Style style, std::mt19937& rng, std::vector<uint8_t>& out,
        std::vector<float>* heights = nullptr, bool* offRoute = nullptr) const; // where it expects to be after every tick
    // For the report.
    std::string describe(View const& view) const;

private:
    // One learned number: an average that needs a few looks before it counts.
    struct Seen {
        float value = 0.f;
        int count = 0;
        void add(float v) {
            count = std::min(count + 1, 40);
            value += (v - value) / static_cast<float>(count);
        }
        // Skips odd ones out, like bumping into something, unless they keep coming.
        void addUsual(float v) {
            if (count >= 6 && std::abs(v - value) > std::abs(value) * .4f) {
                if (++odd < 12) return;
                count = 0;
            }
            odd = 0;
            add(v);
        }
        int odd = 0;
    };
    // Everything is stored as if gravity pulls down.
    struct Moves {
        Seen fall[2], lift[2]; // change of speed per tick: released / held, each while sinking and rising
        Seen jump;             // speed right after a click
        Seen delay;            // ticks between clicking on the ground and moving
        Seen wave[2];          // speed of the wave: released / held
        Seen lag;              // ship and wave: 1 = a click only works one tick later
        float fastestDown = -1e9f, fastestUp = 1e9f; // only known once it stops getting faster
        int steady = 0;
        struct Throw { Seen speed; bool flips = false; };
        std::map<int, Throw> throws; // what each kind of orb and pad does
        // Slopes work differently for every gamemode and steepness.
        struct Ride {
            Seen above;  // height of the player's middle over the surface
            Seen speed;  // while on it
            Seen launch; // right after leaving it
            Seen jump;   // clicking on it
        };
        std::map<int, Ride> rides;
        // Robot: it keeps going up for as long as the button is held, up to a limit.
        Seen boost;        // change of speed per tick while that lasts
        int boostEnd = 0;  // ticks until it stops by itself, 0 = not seen yet
        Seen turn; // how much speed is left after a gravity portal
    };
    struct Body {
        float y, dy;
        bool flip, ground;
        int wait; // ticks until the click does something, 0 = nothing waiting
        int thrownBy; // orb or pad that was just used, -1 = none
        bool thrown;  // it takes effect on the next tick
        int passed;   // the last portal it went through, -1 = none
        int ride;     // slope it is on, 0 = none
        Mode mode;
        bool mini;
        Moves const* moves;
        float floor, ceil;
        int boost = 0; // robot: ticks since it jumped with the button still held, 0 = not going up like that
    };
    struct State {
        Body body[2];
        bool held;
        bool done;   // reached something it cannot predict, like a portal
        int from;    // state it came from
        uint8_t hold;
        int clicks;
        int missed; // gates it flew past
        int used;   // orbs, pads and portals it used
        int since; // ticks since the last press or release
        float value;
    };

    std::map<int, Moves> m_moves;
    float m_ground = 1e9f; // lowest place the player stood on
    View m_last;
    bool m_hasLast = false, m_lastHold = false;
    int m_heldFor = 0, m_stoodFor[2] = {}, m_boostFor[2] = {}; // in ticks
    int m_lastRide[2] = {};    // slope at the last view, 0 = none
    int m_lastTouched[2] = {}; // orb or pad at the last view, 0 = none

    static int key(Mode mode, bool mini, float dx);
    void watchOne(View const& before, View const& now, bool held, bool pressed, int& stoodFor, int& boostFor, int touched, int rideBefore, int rideNow, float above);
    static float rise(Thing const& slope) { return (slope.at[1].second - slope.at[0].second) / std::max(slope.at[1].first - slope.at[0].first, 1.f); }
    static int rideKey(Thing const& slope, bool flip) { return (static_cast<int>(std::lround(rise(slope) * 20.f)) * 4 + (slope.slope > 0) * 2 + flip) * 2 + 1; }
    static float usualHeight(Thing const& slope, float size) { return size * std::sqrt(1.f + rise(slope) * rise(slope)); }
    // What it learned for this gamemode and size. At a new speed, the closest other speed will do at first.
    Moves const* movesOf(Mode mode, bool mini, float dx) const;
    mutable std::map<int, Moves> m_waves; // a wave always goes diagonally, nothing to learn there
    static bool knowsMoves(Moves const& m, Mode mode);
    static int throwKey(Thing const& thing) { return thing.type * 2 + (thing.kind == Kind::Pad) + 1; }
    bool knowsOne(View const& view) const;
};

}
