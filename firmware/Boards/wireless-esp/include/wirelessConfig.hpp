#pragma once
#include "microbus/src/packet.hpp"

namespace microbus::wireless {
struct WirelessBuffers {
    // Two schedule entries leave room for the bridge fragment header and
    // an entire 176-byte wired message in a single Wi-Fi datagram.
    using Radio = Frame<188, 750, 2, 3>;
    static_assert(Radio::capacity == kMaxDataSize + 2);
    static constexpr unsigned agents = 1, routes = 16, depth = 1;
    static constexpr int wiredRx = 3, wiredNodeTx = 4, wiredMasterTx = 4;
    static constexpr int radioNodeRx = 3, radioNodeTx = 3;
    static constexpr int radioMasterRx = 3, radioMasterTx = 3;
};
}
