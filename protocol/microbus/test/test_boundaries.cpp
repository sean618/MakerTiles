// Model-based checks independent of the slot simulator.
#include <algorithm>
#include <array>
#include <cassert>
#include <deque>
#include <random>

#include "microbus/src/microbus.hpp"

namespace microbus::test {
namespace {

template<int Capacity>
void compareFifo() {
    RingBuffer<unsigned, Capacity> fifo;
    std::deque<unsigned> model;
    std::mt19937 rng(1234 + Capacity);
    for (unsigned step = 0; step < 20000; ++step) {
        const unsigned op = rng() % 100;
        if (op == 0) {
            fifo.clear();
            model.clear();
        } else if (op < 52 && model.size() < Capacity - 1) {
            fifo.push(step);
            model.push_back(step);
        } else if (!model.empty()) {
            fifo.pop();
            model.pop_front();
        }
        assert(fifo.empty() == model.empty());
        assert(fifo.full() == (model.size() == Capacity - 1));
        assert(fifo.size() == model.size());
        if (model.empty()) assert(!fifo.front());
        else assert(*fifo.front() == model.front());
        size_t index = 0;
        fifo.forEachLive([&](unsigned value) {
            assert(index < model.size() && model[index] == value);
            ++index;
        });
        assert(index == model.size());
    }
}

void checkReceivePool() {
    RxQueue<5> queue{};
    queue.init();
    for (int cycle = 0; cycle < 100; ++cycle) {
        for (NodeId id : {1, 2, 1, 3}) {
            auto* entry = queue.findFreePacket();
            assert(entry);
            entry->packet.node.srcNodeId = id;
            queue.addDataPacket(entry);
        }
        assert(!queue.findFreePacket());
        queue.removeAllPackets(1);
        queue.removeAllPackets(1);
        for (NodeId id : {2, 3}) {
            auto* packet = queue.peekNextDataPacket();
            assert(packet && packet->node.srcNodeId == id);
            assert(queue.peekNextDataPacket() == packet);
            assert(queue.popNextDataPacket());
        }
        assert(!queue.peekNextDataPacket());
    }
}

void checkAllWindows() {
    // Use integer arithmetic as the oracle, independently of wrapAdd/wrapSub.
    for (int start = 0; start < 255; ++start) {
        for (int length = 0; length <= 20; ++length) {
            TxWindow window{};
            window.start = start;
            window.end = (start + length) % 255;
            assert(window.empty() == (length == 0));
            assert(window.prevStart() == (start + 254) % 255);
            assert(window.windowEnd() == (start + kSlidingWindowSize) % 255);
            for (int seq = 0; seq < 255; ++seq) {
                int distance = (seq + 255 - start) % 255;
                assert(window.contains(seq) == (distance < length));
                assert(window.isValidPosition(seq) == (distance <= length));
            }
        }
    }
}

void checkCumulativeAcks() {
    TxEngine<1, 6, false> tx{};
    tx.init();
    uint64_t restarts = 0;
    for (int base = 0; base < 6 * 255; base += 6) {
        for (int i = 0; i < 6; ++i) {
            auto* p = tx.allocateTxPacket();
            assert(p);
            p->node.data[0] = i;
            tx.submitAllocatedTxPacket(0, PacketType::NodeData, 1);
        }
        assert(!tx.allocateTxPacket());
        auto transmit = [&](int i) {
            auto* e = tx.nextTxPacketForNode(0);
            assert(e && e->packet.txSeqNum == (base + i) % 255);
            assert(e->packet.node.data[0] == i);
        };
        for (int i = 0; i < 4; ++i) transmit(i);
        assert(!tx.nextTxPacketForNode(0));
        const uint8_t ack = (base + 1) % 255;
        assert(tx.applyAck(0, ack, &restarts) == 2);
        transmit(4);
        transmit(5);
        assert(!tx.nextTxPacketForNode(0));
        for (int i = 0; i < kAcksBeforeWindowRestart; ++i) {
            assert(tx.applyAck(0, ack, &restarts) == 0);
        }
        assert(tx.bufferedCount(0) == 4);
        transmit(2);
        assert(tx.applyAck(0, (base + 5) % 255, &restarts) == 4);
        assert(tx.numStored() == tx.numFreed() && tx.txBufferEmpty(0));
    }
    assert(restarts == 255);
}

void checkNetworkCapacity() {
    NetworkManager network{};
    NodeQueue active{};
    network.init(&active);
    uint8_t ttl[kMaxNodes]{};
    uint32_t full = 0;
    for (int i = 1; i <= kMaxPendingJoins; ++i) {
        network.registerNewNode(ttl, i, &full);
        network.registerNewNode(ttl, i, &full);
        assert(active.numNodes == i);
    }
    network.registerNewNode(ttl, 999, &full);
    assert(active.numNodes == kMaxPendingJoins);
    Packet join{};
    network.txNewNodeResponse(&join);
    assert(dataSize(&join) == kMaxPendingJoins * kNewNodeEntrySize);
    for (int i = 1; i <= kMaxPendingJoins; ++i) {
        auto e = readNewNodeEntry(join.master.data + (i - 1) * kNewNodeEntrySize);
        assert(e.uniqueId == static_cast<uint64_t>(i) && e.nodeId == i);
        network.recordRxPacket(ttl, i);
    }
    assert(!network.hasPendingNewNodes());
    for (int i = kMaxPendingJoins + 1; i < kMaxNodes; ++i) {
        network.registerNewNode(ttl, i, &full);
        network.recordRxPacket(ttl, i);
    }
    network.registerNewNode(ttl, 999, &full);
    assert(full == 1 && active.numNodes == kMaxNodes - 1);
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 1; i < kMaxNodes; ++i) assert(active.getNextNodeAndIncr() == i);

    ttl[1] = 1;
    network.updateTimeUs(ttl, kTtlTickUs - 1);
    assert(ttl[1] == 1);
    network.updateTimeUs(ttl, 1);
    assert(ttl[1] == kRemoveNodeTtl && ttl[2] == kMasterMaxTtl - 1);
    network.updateTimeUs(ttl, kTtlTickUs);
    assert(ttl[1] == kRemoveNodeTtl);
    network.recordRxPacket(ttl, 1);
    assert(ttl[1] == kMasterMaxTtl);

    int32_t remaining = 0;
    nodeRecordTxPacketSent(&remaining);
    nodeUpdateTtlUs(&remaining, kNodeTimeoutUs - 1);
    assert(!nodeHasTimedOut(remaining));
    nodeUpdateTtlUs(&remaining, 1);
    assert(nodeHasTimedOut(remaining));
}

void checkReceiveValidation() {
    Master<5> master{};
    master.init(1);
    auto receive = [&](NodeId source, uint16_t length, uint8_t seq, bool crc) {
        auto* p = master.rxBuffer();
        *p = {};
        setVersionAndType(p, PacketType::NodeData);
        setDataSize(p, length);
        p->node.srcNodeId = source;
        p->node.ackSeqNum = kNoSeq;
        p->txSeqNum = seq;
        master.halfDuplexReceive(crc);
        return master.peekRxPacket();
    };
    for (NodeId id : {kMaxNodes, kUnallocatedNode, kInvalidNode})
        assert(!receive(id, 1, 0, false));
    assert(!receive(1, kMaxDataSize + 1, 0, false));
    assert(!receive(1, 1, 0, true));
    assert(!receive(1, 1, 1, false));
    assert(receive(1, kMaxDataSize, 0, false));
    assert(master.popRxData());
    assert(!receive(1, 1, 0, false));
    assert(receive(1, 1, 1, false));
    assert(master.popRxData());
}
}  // namespace

void testBoundaries() {
    compareFifo<2>();
    compareFifo<3>();
    compareFifo<8>();
    compareFifo<17>();
    checkReceivePool();
    checkAllWindows();
    checkCumulativeAcks();
    checkNetworkCapacity();
    checkReceiveValidation();
}
}  // namespace microbus::test
