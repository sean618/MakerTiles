#pragma once

#include <algorithm>
#include <cstdint>

namespace microbus::wireless {

// All settings are volatile. Zero fallback preserves continuously powered
// interactive agents. Timeouts use elapsed time, including timer wrap.
struct Power {
    uint32_t requested = 0;
    uint32_t fallback = 0;
    uint32_t awakeSeconds = 30;
    uint32_t wakes = 0;
    uint32_t started = 0;
    uint32_t drainingSince = 0;
    bool draining = false;

    void begin(uint32_t now) {
        started = now;
        requested = 0;
        draining = false;
    }
    uint32_t poll(uint32_t now, bool drained) {
        if (!requested && fallback && now - started >=
            std::clamp<uint32_t>(awakeSeconds, 1, 3600) * 1000000u)
            requested = fallback;
        if (!requested) {
            draining = false;
            return 0;
        }
        if (!draining) {
            draining = true;
            drainingSince = now;
        }
        const uint32_t elapsed = now - drainingSince;
        // Let the Microbus ACK for the final command leave first. A failed
        // link must never keep a battery-powered agent awake indefinitely.
        if ((drained && elapsed >= 100000) || elapsed >= 2000000)
            return std::min<uint32_t>(requested, 65535);
        return 0;
    }
};

} // namespace microbus::wireless
