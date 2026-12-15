#pragma once
#include "battery/power.hpp"
#include "FieldProtocol/fpCommon.hpp"

namespace battery {
struct PowerFields {
    Power& power;
    static constexpr auto rw = fp::FieldFlags::Gettable | fp::FieldFlags::Settable;
    static constexpr auto ro = fp::FieldFlags::Gettable;
    fp::FieldEntry fields[7] = {
        {&power.requested, "sleep_seconds", 1, fp::FieldDataType::Uint, 4, rw, nullptr, nullptr, "s"},
        {&power.fallback, "default_sleep_seconds", 1, fp::FieldDataType::Uint, 4, rw, nullptr, nullptr, "s"},
        {&power.awakeSeconds, "awake_timeout_seconds", 1, fp::FieldDataType::Uint, 4, rw, nullptr, nullptr, "s"},
        {&power.wakes, "wake_count", 1, fp::FieldDataType::Uint, 4, ro},
        {&power.lastAwakeMs, "last_awake_ms", 1, fp::FieldDataType::Uint, 4, ro, nullptr, nullptr, "ms"},
        {&power.wakeReason, "wake_reason", 1, fp::FieldDataType::Uint, 4, ro},
        {&power.untilButton, "sleep_until_button", 1, fp::FieldDataType::Boolean, 1, rw},
    };
    fp::FieldTable table{fields, sizeof(fields) / sizeof(fields[0])};
};
} // namespace battery
