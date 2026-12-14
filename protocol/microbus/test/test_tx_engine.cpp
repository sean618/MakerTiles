// Copyright (c) 2025 Sean Bremner
// Licensed under the MIT License. See LICENSE file for details.
//
// MasterTxEngine tests. These pin the exact sliding-window behaviour: the
// numeric assertions (numFreed == 37 / 25, etc.) only hold if the windowing,
// ack handling, and window-restart logic match the reference implementation.

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdlib>

#include "microbus/src/microbus.hpp"

namespace microbus::test {

static uint32_t myRand(uint32_t max) noexcept {
    if (max == 0) {
        return 0;
    }
    return static_cast<uint32_t>(std::rand()) % max;
}

using TestTxEngine = MasterTxEngine<kMaxNodes, 100>;
static TestTxEngine manager;
static uint64_t txWindowRestarts = 0;
static uint8_t ttl = 1;

static void basicInit(NodeQueue& activeTxNodes) noexcept {
    manager = TestTxEngine{};  // reset all state between tests
    manager.init(&activeTxNodes);
}

static void createMasterTxPacket(TestTxEngine* txEngine, NodeId dstNodeId, bool allowFull) noexcept {
    NodeStats stats{};
    uint8_t* packet = txEngine->allocateTxPacket(kMasterNode, &stats);
    if (allowFull && packet == nullptr) {
        return;
    }
    txEngine->submitAllocatedTxPacket(&ttl, kMasterNode, dstNodeId, PacketType::MasterData, 1);
}

static void test_simple() noexcept {
    // Perfect transmission to one node.
    NodeQueue activeTxNodes{};
    basicInit(activeTxNodes);

    const NodeId dstNodeId = 1;
    for (int i = 0; i < 100 / 2; ++i) {
        createMasterTxPacket(&manager, dstNodeId, false);
    }
    for (int i = 0; i < 100 / 2; ++i) {
        Packet* packet = manager.nextTxDataPacket(1);
        assert(packet != nullptr);
        manager.applyAck(dstNodeId, packet->txSeqNum, &txWindowRestarts);
    }
    assert(manager.numStored() == manager.numFreed());
}

static void test_continuous() noexcept {
    NodeQueue activeTxNodes{};
    basicInit(activeTxNodes);
    const NodeId dstNodeId = 0;
    for (int i = 0; i < 100 / 2; ++i) {
        createMasterTxPacket(&manager, dstNodeId, false);
        Packet* packet = manager.nextTxDataPacket(1);
        assert(packet != nullptr);
        manager.applyAck(dstNodeId, packet->txSeqNum, &txWindowRestarts);
    }
    assert(manager.numStored() == manager.numFreed());
}

static void test_multiple_nodes() noexcept {
    NodeQueue activeTxNodes{};
    basicInit(activeTxNodes);
    for (int i = 0; i < 100 / 2; ++i) {
        createMasterTxPacket(&manager, static_cast<NodeId>(i % 5), false);
    }
    for (int i = 0; i < 100 / 2; ++i) {
        Packet* packet = manager.nextTxDataPacket(1);
        assert(packet != nullptr);
        manager.applyAck(packet->master.dstNodeId, packet->txSeqNum, &txWindowRestarts);
    }
    assert(manager.numStored() == manager.numFreed());
}

static void test_simple_with_dropped_packets() noexcept {
    NodeQueue activeTxNodes{};
    basicInit(activeTxNodes);

    const NodeId dstNodeId = 0;
    for (int i = 0; i < 100 / 2; ++i) {
        createMasterTxPacket(&manager, dstNodeId, false);
    }

    uint8_t lastAckSeqNum = 0;
    for (int i = 0; i < 4 * 100; ++i) {
        Packet* packet = manager.nextTxDataPacket(1);
        if (packet != nullptr) {
            if (myRand(10) == 0) {
                // drop: skip tx
            } else if (packet->txSeqNum == lastAckSeqNum + 1) {
                manager.applyAck(dstNodeId, packet->txSeqNum, &txWindowRestarts);
                lastAckSeqNum = packet->txSeqNum;
                if (manager.numStored() == manager.numFreed()) {
                    break;
                }
            }
        } else {
            manager.applyAck(dstNodeId, lastAckSeqNum, &txWindowRestarts);
        }
    }
    assert(manager.numStored() == manager.numFreed());
}

static void test_multiple_nodes_with_dropped_packets() noexcept {
    for (int j = 0; j < 20; ++j) {
        std::array<uint8_t, 5> lastAckSeqNum{};

        NodeQueue activeTxNodes{};
        basicInit(activeTxNodes);

        for (int i = 0; i < 20; ++i) {
            createMasterTxPacket(&manager, static_cast<NodeId>(myRand(5)), false);
        }
        // Mode 0: keep adding packets. Mode 1: just drain them.
        NodeId rxNodeId = 0;
        for (uint8_t mode = 0; mode < 2; ++mode) {
            for (int i = 0; i < 1000; ++i) {
                if (mode == 0 && myRand(10) < 8) {
                    createMasterTxPacket(&manager, static_cast<NodeId>(myRand(5)), true);
                }

                Packet* packet = manager.nextTxDataPacket(1);
                if (packet != nullptr) {
                    if (myRand(10) == 0) {
                        // drop
                    } else if (packet->txSeqNum == lastAckSeqNum[packet->master.dstNodeId] + 1) {
                        lastAckSeqNum[packet->master.dstNodeId] = packet->txSeqNum;
                    }
                }

                rxNodeId++;
                if (rxNodeId == 5) {
                    rxNodeId = 0;
                }
                manager.applyAck(rxNodeId, lastAckSeqNum[rxNodeId], &txWindowRestarts);

                if (mode == 1 && manager.numStored() == manager.numFreed()) {
                    break;
                }
            }
        }
        assert(manager.numStored() == manager.numFreed());
    }
}

static void test_continuous_with_delayed_acks() noexcept {
    NodeQueue activeTxNodes{};
    basicInit(activeTxNodes);
    const NodeId dstNodeId = 1;
    uint8_t lastTxSeqNum = 0;
    for (int i = 0; i < 100 / 2; ++i) {
        createMasterTxPacket(&manager, dstNodeId, false);
        Packet* packet = manager.nextTxDataPacket(1);
        assert(packet != nullptr);
        lastTxSeqNum = std::max(packet->txSeqNum, lastTxSeqNum);

        // Ack just before the sliding window restarts.
        if (i % (kSlidingWindowSize - 1) == 1) {
            manager.applyAck(dstNodeId, lastTxSeqNum - 1, &txWindowRestarts);
        }
    }
    assert(manager.numStored() == manager.numFreed() + 1);
    assert(manager.numStored() == 50);
}

static void test_continuous_with_extra_delayed_acks() noexcept {
    NodeQueue activeTxNodes{};
    basicInit(activeTxNodes);
    const NodeId dstNodeId = 1;
    uint8_t lastTxSeqNum = 0;
    for (int i = 0; i < 100 / 2; ++i) {
        createMasterTxPacket(&manager, dstNodeId, false);
        Packet* packet = manager.nextTxDataPacket(1);
        if (packet) {
            lastTxSeqNum = std::max(packet->txSeqNum, lastTxSeqNum);
        }
        if (i % (kSlidingWindowSize) == 1) {
            manager.applyAck(dstNodeId, lastTxSeqNum - 1, &txWindowRestarts);
        }
    }
    // ~3/4 bandwidth: every 4th packet stalls waiting for an ack.
    assert(manager.numFreed() == 37);
    assert(manager.numStored() == 50);
}

static void test_continuous_with_extra_delayed_acks_2() noexcept {
    NodeQueue activeTxNodes{};
    basicInit(activeTxNodes);
    const NodeId dstNodeId = 1;
    uint8_t lastTxSeqNum = 0;
    for (int i = 0; i < 100 / 2; ++i) {
        createMasterTxPacket(&manager, dstNodeId, false);
        Packet* packet = manager.nextTxDataPacket(1);
        if (packet) {
            lastTxSeqNum = std::max(packet->txSeqNum, lastTxSeqNum);
        }
        if (i % (kSlidingWindowSize + 2) == 1) {
            manager.applyAck(dstNodeId, lastTxSeqNum - 1, &txWindowRestarts);
        }
    }
    // ~3/6 bandwidth.
    assert(manager.numFreed() == 25);
    assert(manager.numStored() == 50);
}

// The USB master serializes submission with DMA. Exercise both possible
// orders when the previous packet is the destination's last outstanding one.
static void test_last_ack_and_submission() noexcept {
    for (bool ackFirst : {false, true}) {
        NodeQueue active{};
        basicInit(active);
        constexpr NodeId dst = 1;
        createMasterTxPacket(&manager, dst, false);
        const auto seq = manager.nextTxDataPacket(1)->txSeqNum;
        NodeStats stats{};
        auto* data = manager.allocateTxPacket(kMasterNode, &stats);
        assert(data);
        data[0] = 42;
        if (ackFirst) {
            manager.applyAck(dst, seq, &txWindowRestarts);
            assert(active.numNodes == 0);
        }
        manager.submitAllocatedTxPacket(&ttl, kMasterNode, dst, PacketType::MasterData, 1);
        if (!ackFirst) {
            manager.applyAck(dst, seq, &txWindowRestarts);
        }
        assert(active.numNodes == 1 && active.getNode(0) == dst);
        auto* next = manager.nextTxDataPacket(1);
        assert(next && next->master.data[0] == 42);
        manager.applyAck(dst, next->txSeqNum, &txWindowRestarts);
        assert(active.numNodes == 0);
    }
}

static void test_first_packet_lost() noexcept {
    TxEngine<1, 4, false> tx;
    tx.init();
    auto* packet = tx.allocateTxPacket();
    assert(packet);
    tx.submitAllocatedTxPacket(0, PacketType::NodeData, kMaxDataSize);
    assert(tx.nextTxPacketForNode(0)->packet.txSeqNum == 0);
    assert(tx.nextTxPacketForNode(0) == nullptr);
    uint64_t restarts = 0;
    for (int i = 0; i < kAcksBeforeWindowRestart; ++i) {
        assert(tx.applyAck(0, kNoSeq, &restarts) == 0);
    }
    assert(restarts == 1);
    assert(&tx.nextTxPacketForNode(0)->packet == packet);
    assert(tx.applyAck(0, 0, &restarts) == 1);
}

static void test_window_wrap() noexcept {
    TxWindowManager<1> windows{};
    windows.reset();
    Packet packet{};
    uint64_t restarts = 0;
    auto release = [](NodeId, uint8_t) {};
    for (int seq = 0; seq < kSeqModulus - kSlidingWindowSize; ++seq) {
        windows.assignTxSeq(0, packet);
        assert(windows.nextTxSeq(0) == seq);
        windows.processAck(seq, 0, release, &restarts);
    }
    for (int i = 0; i < 6; ++i) windows.assignTxSeq(0, packet);
    assert(windows.bufferedCount(0) == 6);
    for (int i = 251; i <= 254; ++i) assert(windows.nextTxSeq(0) == i);
    assert(windows.nextTxSeq(0) == kNoSeq);
    windows.processAck(kNoSeq, 0, release, &restarts);
    assert(windows.bufferedCount(0) == 6);
    windows.processAck(254, 0, release, &restarts);
    assert(windows.bufferedCount(0) == 2);
    assert(windows.nextTxSeq(0) == 0);
}

static void test_cancel_and_reset() noexcept {
    Master<5> master{};
    master.init(4);
    for (int i = 0; i < 30; ++i) {
        auto* data = master.allocateTxPacket();
        assert(data);
        master.submitTxPacket(1, 1);  // node has gone away
    }
    assert(master.fullDuplexEndSlot() == 30);
    assert(master.fullDuplexEndSlot() == 0);

    Node<4, 4> node{};
    node.init(7);
    auto join = [&](NodeId id) {
        Packet* request = nullptr;
        for (int i = 0; !request && i <= kMaxJoinBackoff; ++i) {
            node.halfDuplexTransmit(&request);
        }
        assert(request && packetType(request) == PacketType::NewNodeRequest);
        auto* response = node.rxBuffer();
        *response = {};
        setVersionAndType(response, PacketType::NewNodeResponse);
        response->master.dstNodeId = kUnallocatedNode;
        setDataSize(response, kNewNodeEntrySize);
        writeNewNodeEntry(response->master.data, NewNodeEntry{7, id});
        node.halfDuplexReceive(false);
        assert(node.nodeId == id);
    };
    join(1);
    auto* data = node.allocateTxPacket();
    assert(data);
    *node.rxBuffer() = {};
    setVersionAndType(node.rxBuffer(), PacketType::MasterReset);
    node.halfDuplexReceive(false);
    node.submitTxPacket(0, 1);
    assert(node.txBuffered() == 0);
    data = node.allocateTxPacket();
    assert(data == nullptr);

    join(2);
    data = node.allocateTxPacket();
    assert(data);
    data[0] = 42;
    node.submitTxPacket(0, 1);
    Packet* tx = nullptr;
    node.halfDuplexTransmit(&tx);
    assert(tx && tx->node.srcNodeId == 2 && tx->txSeqNum == 0 && tx->node.data[0] == 42);
}

void testTxManager() noexcept {
    test_first_packet_lost();
    test_window_wrap();
    test_cancel_and_reset();
    test_last_ack_and_submission();
    test_simple();
    test_continuous();
    test_multiple_nodes();
    test_simple_with_dropped_packets();
    test_multiple_nodes_with_dropped_packets();
    test_continuous_with_delayed_acks();
    test_continuous_with_extra_delayed_acks();
    test_continuous_with_extra_delayed_acks_2();
}

}  // namespace microbus::test
