// Copyright (c) 2025 Sean Bremner
// Licensed under the MIT License. See LICENSE file for details.
//
// NetworkManager join handshake test.

#include <array>
#include <cassert>
#include <cstdint>

#include "microbus/src/microbus.hpp"

namespace microbus::test {

static void test_new_node_given_id() noexcept {
    uint32_t statsNodeJoined = 0;
    uint32_t networkFullCount = 0;

    // Master side.
    Packet masterPacket{};
    NetworkManager nwManager{};
    std::array<uint8_t, kMaxNodes> nodeTtl{};

    // Node side.
    Packet nodePacket{};
    const uint64_t uniqueId = 7;
    NodeId nodeId = kInvalidNode;
    int32_t timeToLive = 0;

    NodeQueue activeNodes{};
    nwManager.init(&activeNodes);

    // Node asks for an id; master allocates one and broadcasts it; node adopts it.
    makeNewNodeRequest(&nodePacket, uniqueId);
    nwManager.rxNewNodeRequest(nodeTtl.data(), &nodePacket, &networkFullCount);
    nwManager.txNewNodeResponse(&masterPacket);
    rxNewNodeResponse(&masterPacket, uniqueId, &nodeId, &timeToLive, &statsNodeJoined);

    assert(nodeId == kFirstNode);
}

static void test_join_slots_have_no_ack() noexcept {
    Master<5> master{};
    master.init(kMaxScheduledSlots);
    bool sawJoin = false;
    for (int slot = 0; slot < 100; ++slot) {
        Packet *tx, *rx;
        master.fullDuplexBeginSlot(&tx, &rx, false);
        for (int i = 0; i < kMaxScheduledSlots; ++i) {
            if (tx->master.nextTxNodeId[i] == kUnallocatedNode) {
                assert(tx->master.nextTxNodeAckSeqNum[i] == kNoSeq);
                sawJoin = true;
            }
        }
        *rx = {};
        master.fullDuplexEndSlot();
    }
    assert(sawJoin);
}

static void test_disconnect_during_read() noexcept {
    RxQueue<4> rx{};
    rx.init();
    auto* first = rx.findFreePacket();
    first->packet.node.srcNodeId = 1;
    rx.addDataPacket(first);
    auto* second = rx.findFreePacket();
    second->packet.node.srcNodeId = 1;
    rx.addDataPacket(second);
    assert(rx.peekNextDataPacket() == &first->packet);
    rx.removeAllPackets(1);
    assert(rx.findFreePacket() == second);
    rx.init();  // A reset must also leave the borrowed bytes intact.
    assert(rx.findFreePacket() != first);
    assert(rx.peekNextDataPacket()->node.srcNodeId == 1);
    assert(rx.popNextDataPacket());
    assert(rx.findFreePacket() == first);
}

void testNetworkManager() noexcept {
    test_join_slots_have_no_ack();
    test_disconnect_during_read();
    test_new_node_given_id();
}

}  // namespace microbus::test
