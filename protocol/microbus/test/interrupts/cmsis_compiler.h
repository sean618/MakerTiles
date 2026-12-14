#pragma once
#include <stdint.h>

// Single pending interrupt, synchronously delivered on unmask.
inline uint32_t simulatedMask = 0;
inline void (*pendingInterrupt)() = nullptr;

inline uint32_t __get_PRIMASK() { return simulatedMask; }
inline void __disable_irq() { simulatedMask = 1; }
inline void __set_PRIMASK(uint32_t mask) {
    simulatedMask = mask;
    if (!mask && pendingInterrupt) {
        auto handler = pendingInterrupt;
        pendingInterrupt = nullptr;
        handler();
    }
}
