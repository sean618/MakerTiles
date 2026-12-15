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
    auto* first = rx.findFreePacket();
    first->packet.node.srcNodeId = 1;
    rx.addDataPacket(first);
    auto* second = rx.findFreePacket();
    second->packet.node.srcNodeId = 1;
    rx.addDataPacket(second);
    assert(rx.peekNextDataPacket() == &first->packet);
    rx.removeAllPackets(1);
    assert(rx.findFreePacket() == second);
    rx.reset();  // A reset must also leave the borrowed bytes intact.
    assert(rx.findFreePacket() != first);
    assert(rx.peekNextDataPacket()->node.srcNodeId == 1);
    assert(rx.popNextDataPacket());
    assert(rx.findFreePacket() == first);
}

static void test_reset_preserves_active_slots() noexcept {
    RxQueue<4> rx{};
    auto* front = rx.findFreePacket();
    front->packet.node.data[0] = 11;
    rx.addDataPacket(front);
    assert(rx.peekNextDataPacket() == &front->packet);

    auto* queued = rx.findFreePacket();
    queued->packet.node.data[0] = 22;
    rx.addDataPacket(queued);
    auto* dma = rx.findFreePacket();
    dma->packet.node.data[0] = 33;

    assert(rx.startReceive(dma) == dma);
    assert(rx.findFreePacket() == queued);
    assert(queued->packet.node.data[0] == 22);  // No payload clearing.
    assert(dma->inUse && dma->packet.node.data[0] == 33);
    assert(rx.peekNextDataPacket()->node.data[0] == 11);
    assert(rx.popNextDataPacket());
    assert(!rx.peekNextDataPacket());
}

static void test_timeout_after_dma_start() noexcept {
    Node<3> node{};
    node.init(42);
    node.nodeId = 1;
    node.timeToLive = 1;
    auto* previous = node.rxBuffer();
    setVersionAndType(previous, PacketType::MasterData);
    previous->master.dstNodeId = 1;
    setDataSize(previous, 1);

    Packet *tx, *dma;
    node.fullDuplexBeginSlot(&tx, &dma, false);
    assert(dma != previous);
    setVersionAndType(dma, PacketType::MasterEmpty);
    node.updateTimeUs(2);
    node.fullDuplexEndSlot();
    assert(node.nodeId == kUnallocatedNode);
    assert(node.rxBuffer() == dma);
    assert(packetType(dma) == PacketType::MasterEmpty);
    assert(!node.peekRxPacket());

    // An explicit restart has no preceding transfer. Ignore the old header.
    node.init(42);
    assert(node.rxBuffer()->protocolVersionAndPacketType == 0);
    Master<3> master{};
    master.init(1);
    setVersionAndType(master.rxBuffer(), PacketType::NewNodeRequest);
    master.init(1);
    assert(master.rxBuffer()->protocolVersionAndPacketType == 0);
}

void testNetworkManager() noexcept {
    test_reset_preserves_active_slots();
    test_timeout_after_dma_start();
    test_join_slots_have_no_ack();
    test_disconnect_during_read();
    test_new_node_given_id();
}

}  // namespace microbus::test
