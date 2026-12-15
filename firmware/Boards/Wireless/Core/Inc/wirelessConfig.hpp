#pragma once

#include "microbus/src/packet.hpp"

namespace microbus::wireless {
// Shared by the G030 firmware and the full-system simulation. Only the
// active role occupies RAM. Each agent consumes one of the 16 routes.
struct WirelessBuffers {
    using Radio = Frame<32, 1000, 4>;
    static constexpr unsigned agents = 2;
    static constexpr unsigned routes = 16;
    static constexpr unsigned depth = 1;

    static constexpr int wiredRx = 3;
    static constexpr int wiredNodeTx = 4;
    static constexpr int wiredMasterTx = 4;
    static constexpr int radioNodeRx = 4;
    static constexpr int radioNodeTx = 4;
    static constexpr int radioMasterRx = 5;
    static constexpr int radioMasterTx = 8;
};
} // namespace microbus::wireless
