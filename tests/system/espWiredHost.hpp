#pragma once
#include "esp32/wireFrame.hpp"
#include <cassert>
namespace microbus::wireless {
// Exercise the controller's one-slot-ahead staging against the real USB
// scheduler. Every granted reply must match the final, refreshed packet.
struct WiredHost {
    esp32::WireCodec codec;
    esp32::WireFrame staged{};
    bool ready = false;
    WiredHost() { codec.init(); }
    template<class MasterLink, class NodeLink>
    void step(MasterLink& master, NodeLink& node) {
        bool seed = true;
        Packet *tx, *rx, *reply, *in;
        master.updateTimeUs(500);
        master.fullDuplexBeginSlot(&tx, &rx, false);
        esp32::WireFrame frame;
        codec.encode(tx, frame, seed);
        master.fullDuplexEndSlot();
        node.updateTimeUs(500);
        node.fullDuplexBeginSlot(&reply, &in, false);
        *rx = {};
        if (reply) {
            assert(ready);
            codec.refreshAck(staged, reply->node.ackSeqNum);
            assert(codec.decode(staged, *rx, seed, false));
            assert(!std::memcmp(rx, reply, kHeaderSize + dataSize(reply)));
        }
        node.fullDuplexEndSlot();
        ready = node.preparedReply() != nullptr;
        if (ready) codec.encode(node.preparedReply(), staged, seed);
        assert(codec.decode(frame, *in, seed, false));
    }
};
}
