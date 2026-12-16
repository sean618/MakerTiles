#pragma once

#include <algorithm>
#include <cstdint>

namespace battery {

// Display estimate for a single 4.2 V Li-ion cell. No capacity or cell ID.
// Charging can continue at the float voltage until the current tapers.
inline uint32_t percent(uint32_t mv, bool charging) {
    struct Point { uint16_t mv, percent; };
    static constexpr Point curve[] = {
        {3300, 0}, {3400, 5}, {3500, 10}, {3600, 20}, {3700, 30},
        {3800, 50}, {3900, 70}, {4000, 80}, {4100, 90}, {4200, 100}
    };
    if (mv <= curve[0].mv) return 0;
    Point low = curve[0];
    for (unsigned i = 1; i < sizeof(curve) / sizeof(Point); ++i) {
        Point high = curve[i];
        if (charging && high.mv == 4200) high.percent = 95;
        if (mv <= high.mv) {
            const auto span = high.mv - low.mv;
            return low.percent + ((mv - low.mv) * (high.percent - low.percent) + span / 2) / span;
        }
        low = high;
    }
    return low.percent;
}

struct Gauge {
    uint32_t mv = 0, ma = 0, level = 0;
    bool present = false, charging = false, charged = false;
    uint32_t wakeMv = 0, correctionMv = 0;

    // The switched divider cannot see a cell with SW1 open. A charger
    // can also drive the empty socket, pulsing CHRG every 0.5-2 seconds.
    void observePins(uint32_t now, bool charge, bool standby) {
        if (!observed || charge != chrgPin || standby != standbyPin) {
            if (observed && charge != chrgPin) {
                if (edgeSeen && now - lastEdge <= 2200) {
                    pulsing = true;
                    suspectSince = now;
                }
                edgeSeen = true;
                lastEdge = now;
            }
            if (observed || charge || standby) invalidatePair();
            observed = true;
            changed = now;
            chrgPin = charge;
            standbyPin = standby;
        }
        if (pulsing && now - suspectSince > 2400) pulsing = false;
    }

    void wake(uint32_t now, uint32_t unloadedMv) {
        *this = {};
        wakeMv = unloadedMv;
        wakeTime = now;
    }

    void sample(uint32_t now, uint32_t voltage, uint32_t current) {
        const bool plausible = voltage >= 2000 && voltage <= 4500;
        const bool stable = now - changed >= 2200;
        const bool available = plausible && !pulsing && !(chrgPin && standbyPin)
                               && (present || !(chrgPin || standbyPin) || stable);
        if (!plausible || pulsing) invalidatePair();
        if (!samples || plausible != validVoltage) {
            voltageSum = voltage * 8;
            currentSum = current * 8;
            validVoltage = plausible;
            samples = true;
        } else {
            voltageSum = voltageSum - voltageSum / 8 + voltage;
            currentSum = currentSum - currentSum / 8 + current;
        }
        mv = voltageSum / 8;
        ma = currentSum / 8;
        charging = available && chrgPin;
        charged = available && stable && standbyPin && mv >= 4050;
        correctionMv = 0;
        if (available && !chrgPin && !standbyPin && wakeMv && now - wakeTime < 15000) {
            // Estimate sag once the load settles, then scale it with current.
            // Reject large steps, very light loads and stale references.
            if (!paired && now - wakeTime >= 400) {
                paired = true;
                if (ma >= 25 && wakeMv > mv && wakeMv - mv <= 200)
                    milliohms = std::min<uint32_t>(1000u, (wakeMv - mv) * 1000 / ma);
            }
            correctionMv = std::min<uint32_t>(200u, ma * milliohms / 1000);
        } else if (now - wakeTime >= 15000) {
            invalidatePair();
        }
        const uint32_t estimate = charged ? 100 : percent(mv + correctionMv, charging || standbyPin);
        // Suppress one-point chatter without pinning the end points.
        if (!available || !present || estimate == 0 || estimate == 100 ||
            level == 0 || level == 100 || estimate > level + 1 || level > estimate + 1)
            level = available ? estimate : 0;
        present = available;
    }

private:
    void invalidatePair() { paired = true; milliohms = 0; }
    bool observed = false, chrgPin = false, standbyPin = false;
    bool edgeSeen = false, pulsing = false, validVoltage = false, samples = false;
    bool paired = false;
    uint32_t lastEdge = 0, suspectSince = 0, changed = 0;
    uint32_t voltageSum = 0, currentSum = 0, wakeTime = 0, milliohms = 0;
};

} // namespace battery
