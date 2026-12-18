#pragma once
#include "wireless/udpBridge.hpp"

namespace microbus::wireless {
struct WirelessBuffers {
    using Radio = Frame<188, 500, 2, 32>;
    static constexpr unsigned agents = 2, routes = 16, depth = 8;
    static constexpr int wiredRx = 12, wiredNodeTx = 12, wiredMasterTx = 16;
    static constexpr int radioMasterTx = Radio::window;
};

template<>
struct RadioLinks<WirelessBuffers::Radio, WirelessBuffers> {
    using Remote = udp::Bridge<WirelessBuffers::Radio, 1, false>;
    template<unsigned N>
    using Host = udp::Bridge<WirelessBuffers::Radio, N, true>;
};
}
