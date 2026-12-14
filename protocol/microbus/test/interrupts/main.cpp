#include <algorithm>
#include <cassert>
#include "microbus/src/microbus.hpp"

namespace {
using namespace microbus;

void nestedGuards() {
    __disable_irq();
    pendingInterrupt = [] { assert(__get_PRIMASK() == 0); };
    {
        detail::InterruptGuard outer;
        {
            detail::InterruptGuard inner;
            assert(__get_PRIMASK() == 1);
        }
        assert(__get_PRIMASK() == 1);
    }
    assert(__get_PRIMASK() == 1 && pendingInterrupt);
    __set_PRIMASK(0);
    assert(!pendingInterrupt);
}

RxQueue<4> rx;

void publish(uint8_t value) {
    auto* slot = rx.findFreePacket();
    assert(slot);
    std::fill_n(slot->packet.node.data, kMaxDataSize, value);
    rx.addDataPacket(slot);
}

void checkPayload(const Packet* packet, uint8_t value) {
    assert(packet);
    for (auto byte : packet->node.data) assert(byte == value);
}

void resetDuringRead() {
    rx.init();
    // An interrupt on the empty return path must leave the new packet queued.
    pendingInterrupt = [] { publish(1); };
    assert(!rx.peekNextDataPacket());
    assert(!pendingInterrupt);
    publish(2);
    pendingInterrupt = [] {
        rx.init();
        publish(3);
        publish(4);
        assert(!rx.findFreePacket());
    };
    // The ISR runs after the front is pinned but before the caller reads it.
    auto* borrowed = rx.peekNextDataPacket();
    assert(!pendingInterrupt);
    checkPayload(borrowed, 1);
    pendingInterrupt = [] { publish(5); };
    assert(rx.popNextDataPacket());
    assert(!pendingInterrupt);
    for (auto value : {3, 4, 5}) {
        checkPayload(rx.peekNextDataPacket(), value);
        assert(rx.popNextDataPacket());
    }
    assert(!rx.peekNextDataPacket());
}

Node<4, 4> node;

void resetDuringWrite() {
    node.init(123);
    node.nodeId = kFirstNode;
    pendingInterrupt = [] { node.reset(); };
    auto* cancelled = node.allocateTxPacket();
    assert(cancelled && !pendingInterrupt);
    cancelled[0] = 42;
    node.submitTxPacket(kMasterNode, 1);
    assert(!node.txBuffered());

    for (unsigned split = 0; split <= kMaxDataSize; ++split) {
        node.init(123);
        node.nodeId = kFirstNode;
        auto* bytes = node.allocateTxPacket();
        assert(bytes);
        std::fill_n(bytes, split, 1);
        node.reset();
        std::fill_n(bytes + split, kMaxDataSize - split, 2);
        node.submitTxPacket(kMasterNode, kMaxDataSize);
        assert(!node.txBuffered() && !node.allocateTxPacket());

        node.nodeId = kFirstNode;
        bytes = node.allocateTxPacket();
        assert(bytes);
        std::fill_n(bytes, kMaxDataSize, 3);
        pendingInterrupt = [] {
            assert(node.txBuffered() == 1);
            node.reset();
        };
        node.submitTxPacket(kMasterNode, kMaxDataSize);
        assert(!pendingInterrupt && !node.txBuffered());
    }
}
}

int main() {
    nestedGuards();
    resetDuringRead();
    resetDuringWrite();
    assert(__get_PRIMASK() == 0);
}
