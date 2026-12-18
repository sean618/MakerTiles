#pragma once
#include "microbus/src/microbus.hpp"

namespace microbus::wireless {
inline Packet copyFrame(Packet* p) {
    Packet frame{};
    if (p) std::memcpy(&frame, p, kHeaderSize + dataSize(p));
    return frame;
}
template <typename MasterLink, typename... Nodes>
uint8_t spi(MasterLink& master, Nodes&... nodes) {
    Packet *tx, *rx;
    master.updateTimeUs(500);
    master.fullDuplexBeginSlot(&tx, &rx, false);
    auto out = copyFrame(tx);
    auto freed = master.fullDuplexEndSlot();
    unsigned replies = 0;
    *rx = {};
    auto step = [&](auto& node) {
        Packet *reply = nullptr, *in;
        node.updateTimeUs(500);
        node.fullDuplexBeginSlot(&reply, &in, false);
        if (reply) *rx = ++replies == 1 ? copyFrame(reply) : Packet{};
        node.fullDuplexEndSlot();
        *in = out;
    };
    (step(nodes), ...);
    return freed;
}

}
