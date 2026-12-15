#pragma once

#include <algorithm>
#include <cstdint>

namespace battery {

// Only the fallback policy survives a cold boot. A one-shot command must
// never put a newly provisioned board back to sleep on every restart.
struct Power {
    // Only the explicit one-shot button command can disable the RTC.
    static constexpr uint32_t buttonOnly = UINT32_MAX;
    bool untilButton = false;
    uint32_t requested = 0;
    uint32_t fallback = 0;
    uint32_t awakeSeconds = 30;
    uint32_t wakes = 0;
    uint32_t lastAwakeMs = 0;
    uint32_t started = 0;
    uint32_t drainingSince = 0;
    enum Reason : uint32_t { ColdBoot, Timer, Button, Failure };
    uint32_t wakeReason = ColdBoot;
    static constexpr uint32_t responseGraceMs = 250;
    bool draining = false;

    uint32_t settings() const {
        return std::min(fallback, uint32_t{65535}) |
               (std::clamp<uint32_t>(awakeSeconds, 1, 3600) << 16);
    }
    static constexpr uint64_t record(uint32_t value) {
        return (uint64_t(~value) << 32) | value;
    }
    void restoreRecord(uint64_t stored) {
        const auto value = uint32_t(stored);
        if (stored == record(value) && (value >> 16) && (value >> 16) <= 3600)
            restore(value);
    }
    void restore(uint32_t value) {
        fallback = value & 0xffff;
        awakeSeconds = value >> 16;
    }
    void begin(uint32_t now) {
        started = now;
        untilButton = false;
        requested = 0;
        draining = false;
    }

    // Called with FieldProtocol writes excluded. Zero cancels a one-shot.
    uint32_t poll(uint32_t now, bool pendingTx = false) {
        const auto elapsed = now - started;
        const bool due = fallback && elapsed >= std::clamp<uint32_t>(awakeSeconds, 1, 3600) * 1000u;
        const auto seconds = requested ? requested : (due ? fallback : 0);
        if (!untilButton && !seconds) {
            draining = false;
            return 0;
        }
        if (!draining) {
            drainingSince = now;
            draining = true;
        }
        const auto waiting = now - drainingSince;
        // A missing master must not defeat autonomous shutdown.
        if (waiting < responseGraceMs || (pendingTx && waiting < 2000)) return 0;
        lastAwakeMs = elapsed;
        return untilButton ? buttonOnly : std::min<uint32_t>(seconds, 65535);
    }
    void resume(uint32_t now, Reason reason) {
        wakeReason = reason;
        if (reason == Timer || reason == Button) ++wakes;
        begin(now);
    }
};

} // namespace battery
