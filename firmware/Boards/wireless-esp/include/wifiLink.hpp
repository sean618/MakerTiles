#pragma once
#include "Libraries/wireless.h"
#include "wifiPacket.hpp"

namespace microbus::wireless {
// Wi-Fi is point-to-point. Both ends can send on each tick. Delayed UDP
// replies retain Microbus sequence numbers, flow control and retransmission.
class WifiLink {
    using F = BoardFrame;
    static constexpr unsigned header = 6 + 2 * F::slots;
    static_assert(header + F::capacity == sizeof(tilewifi::Datagram::frame));

    static bool accept(F& packet, const tilewifi::Datagram& in, tilewifi::Side local) {
        if (!in.valid() || in.side == local || in.length < header) return false;
        std::memcpy(&packet, in.frame, in.length);
        const auto size = dataSize(&packet);
        if (protocolVersion(&packet) != kProtocolVersion || header + size != in.length)
            return false;
        switch (packetType(&packet)) {
            case PacketType::MasterReset:
            case PacketType::MasterEmpty: return local == tilewifi::agent && !size;
            case PacketType::MasterData: return local == tilewifi::agent && size;
            case PacketType::NewNodeResponse:
                return local == tilewifi::agent && size && size % kNewNodeEntrySize == 0;
            case PacketType::NewNodeRequest:
                return local == tilewifi::controller && size == kNewNodeEntrySize &&
                       readNewNodeEntry(packet.node.data).uniqueId != 0;
            case PacketType::NodeData:
            case PacketType::NodeEmpty:
                return local == tilewifi::controller && packet.node.srcNodeId == 1 &&
                       (packetType(&packet) == PacketType::NodeData) == (size != 0);
            default: return false;
        }
    }

    template<class Link>
    static void step(Link& link, tilewifi::Side side, uint32_t elapsed,
                     const tilewifi::Datagram& in, tilewifi::Datagram& out) {
        link.updateTimeUs(elapsed);
        auto rx = link.rxBuffer();
        bool ok = accept(*rx, in, side);
        if (!ok) *rx = {};
        F* tx = nullptr;
        link.fullDuplexBeginSlot(&tx, &rx, !ok);
        out = {};
        // Empty frames may point to a short stub. Copy only the valid prefix
        // before EndSlot releases the outgoing queue entry.
        unsigned count = tx ? header + dataSize(tx) : 0;
        if (count) std::memcpy(out.frame, tx, count);
        out.seal(side, count);
        link.fullDuplexEndSlot();
    }
public:
    static void tick(Board& b, uint32_t elapsed, const tilewifi::Datagram& in,
                     tilewifi::Datagram& out) {
        if (b.role() == Role::Controller)
            step(b.controller().radio, tilewifi::controller, elapsed, in, out);
        else if (b.role() == Role::Agent)
            step(b.agent().radio, tilewifi::agent, elapsed, in, out);
        else out = {};
    }
};
}
