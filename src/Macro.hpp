#pragma once
// Writes a run as a GDR2 macro, the replay format many Geometry Dash bots share.
// Format: https://github.com/maxnut/GDReplayFormat
#include <algorithm>
#include <bit>
#include <cstdint>
#include <string>
#include <vector>

namespace bot {

struct MacroInfo {
    std::string levelName;
    uint32_t levelId = 0;
    int gameVersion = 0;
    double ticksPerSecond = 240.0;
    int firstFrame = 0; // the game's own number for tick 0 of the run
    bool twoPlayer = false; // write the same clicks for player 2
};

class MacroWriter {
    std::string m_out;

    // Whole numbers: 7 bits at a time, smallest first.
    void number(uint64_t value) {
        while (value > 0x7F) {
            m_out.push_back(static_cast<char>((value & 0x7F) | 0x80));
            value >>= 7;
        }
        m_out.push_back(static_cast<char>(value));
    }
    void text(std::string const& value) {
        number(value.size());
        m_out += value;
    }
    // Decimals: raw bytes, biggest first.
    template <class Bits>
    void bytes(Bits bits) {
        for (int shift = (sizeof(Bits) - 1) * 8; shift >= 0; shift -= 8) m_out.push_back(static_cast<char>(bits >> shift));
    }

public:
    static std::string write(std::vector<uint8_t> const& run, MacroInfo const& info) {
        // A click is a tick where the button changes.
        std::vector<std::pair<uint64_t, bool>> clicks;
        bool held = false;
        for (size_t i = 0; i < run.size(); i++) {
            if (static_cast<bool>(run[i]) == held) continue;
            held = !held;
            auto frame = static_cast<int64_t>(i) + info.firstFrame;
            clicks.push_back({ static_cast<uint64_t>(std::max<int64_t>(frame, 0)), held });
        }

        MacroWriter w;
        w.m_out = "GDR";
        w.number(2);              // format version
        w.text("");               // no extra data on clicks
        w.text("");               // author
        w.text("Made by Auto Clear");
        w.bytes(std::bit_cast<uint32_t>(static_cast<float>(run.size() / info.ticksPerSecond)));
        w.number(info.gameVersion);
        w.bytes(std::bit_cast<uint64_t>(info.ticksPerSecond));
        w.number(1);              // random seed
        w.number(0);              // coins
        w.number(0);              // low detail mode
        w.number(0);              // platformer
        w.text("Auto Clear");
        w.number(1);
        w.number(info.levelId);
        w.text(info.levelName);
        w.number(0);              // no extra data
        w.number(0);              // no deaths
        w.number(clicks.size() * (info.twoPlayer ? 2 : 1));
        w.number(clicks.size());  // how many are for player 1
        for (int player = 0; player < (info.twoPlayer ? 2 : 1); player++) {
            uint64_t last = 0;
            for (auto [tick, down] : clicks) {
                w.number((tick - last) << 1 | (down ? 1 : 0));
                last = tick;
            }
        }
        return w.m_out;
    }
};

}
