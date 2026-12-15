// Copyright (c) 2026 Sean Bremner
// Licensed under the MIT License. See LICENSE file for details.
#include "microbus/src/wireless.hpp"
#include <cassert>

namespace microbus::test {
namespace {
using namespace wireless;

template <typename P>
void transfer(P* rx, const P* tx) {
    *rx = {};
    if (tx) std::memcpy(rx, tx, sizeof(P) - kCrcBytes - P::capacity + dataSize(tx));
}

template <typename M, typename... Nodes>
void spi(M& master, Nodes*... nodes) {
    Packet *out, *in, *reply = nullptr;
    master.updateTimeUs(256);
    master.fullDuplexEndSlot();
    master.fullDuplexBeginSlot(&out, &in, false);
    unsigned count = 0;
    auto exchange = [&](auto* node) {
        if (!node) return;
        Packet *tx = nullptr, *rx;
        node->updateTimeUs(256);
        node->fullDuplexEndSlot();
        node->fullDuplexBeginSlot(&tx, &rx, false);
        transfer(rx, out);
        if (tx) {
            ++count;
            reply = tx;
        }
    };
    (exchange(nodes), ...);
    transfer(in, count == 1 ? reply : nullptr);
}

struct Simulation {
    Network<> root;
    Controller<2> controller;
    Agent<> a, b;
    Node<6> left, right, direct;
    bool online = true, plugged = true, connected = true;
    uint32_t seed = 3, time = 0, nextRadio = 0;
    unsigned loss = 0;
    bool slip = false;
    unsigned received[2]{};
    uint8_t payload[kMaxDataSize]{};

    Simulation() {
        root.init(100);
        controller.init(100);
        a.init(101);
        b.init(102);
        left.init(201);
        right.init(202);
        direct.init(203);
        for (unsigned i = 0; i < sizeof(payload); ++i) payload[i] = i;
    }
    bool lost() {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 16) % 100 < loss;
    }
    void radio() {
        Payload out{}, reply{};
        const bool sending = controller.slot.begin(controller.radio, out);
        unsigned count = 0;
        for (auto* agent : {&a, &b}) {
            Payload tx{};
            auto& node = agent->radio;
            const bool linked = agent != &a || online;
            const bool missed = slip && agent == &a;
            if (agent->slot.begin(node, tx, nextRadio + (missed ? 100 : 0))) {
                assert(!missed);
                if (linked) {
                    assert(!sending);
                    ++count;
                    reply = tx;
                }
            } else {
                const auto* rx = sending && !lost() && linked ? &out : nullptr;
                agent->slot.receive(node, rx, nextRadio);
            }
        }
        if (!sending)
            controller.slot.receive(controller.radio, count == 1 && !lost() ? &reply : nullptr);
    }
    void run(int ticks) {
        while (ticks--) {
            spi(root.wired, connected ? &controller.wired : nullptr, &direct);
            spi(a.wired, plugged ? &left : nullptr);
            spi(b.wired, &right);
            time += 256;
            if (time >= nextRadio) {
                radio();
                nextRadio += RadioFrame::slotUs;
            }
            a.service();
            b.service();
            controller.service();
            root.service([&](NodeId id, const uint8_t* data, uint16_t size) {
                const auto uid = root.uniqueId(id);
                assert(uid == 201 || uid == 202);
                assert(size == sizeof(payload) && data[0] == uid);
                assert(!std::memcmp(data + 1, payload + 1, size - 1));
                ++received[uid - 201];
                return true;
            });
        }
    }
    void check(Node<6>& tile, uint16_t size) {
        auto* p = tile.peekRxPacket();
        assert(p && dataSize(p) == size);
        assert(!std::memcmp(p->master.data, payload, size));
        tile.popRxData();
        assert(!tile.peekRxPacket());
    }
};

void narrowFrames() {
    using Short = Frame<32, 600, 2>;
    static_assert(Short::capacity == 22);
    NetworkManager manager{};
    NodeQueue active{};
    manager.init(&active);
    uint8_t ttl[kMaxNodes]{};
    uint32_t full = 0;
    for (unsigned id = 1; id <= 3; ++id)
        manager.registerNewNode(ttl, id, &full);
    Short frame{};
    manager.txNewNodeResponse(&frame);
    assert(dataSize(&frame) == 18 && readNewNodeEntry(frame.master.data).uniqueId == 1);
    manager.txNewNodeResponse(&frame);
    assert(readNewNodeEntry(frame.master.data).uniqueId == 3);
    Payload bytes;
    encode(bytes, frame);
    assert(decode(frame, &bytes, true));
    assert(!decode(frame, &bytes, false));
    bytes[3] = 255;
    assert(!decode(frame, &bytes, true));
    Node<4, 4, Short> node{};
    node.init(21);
    AgentSlot<Short> slot;
    assert(!slot.begin(node, bytes, 0));
    slot.receive(node, nullptr, 0);
}

void saturatedReceiver() {
    Master<3> master{};
    Node<6> node{};
    master.init(1);
    node.init(987);
    for (int i = 0; i < 3000; ++i) spi(master, &node);
    assert(valid(node.nodeId));
    unsigned delivered = 0;
    for (int i = 0; i < 1000; ++i) {
        if (auto* p = node.allocateTxPacket()) {
            *p = 1;
            node.submitTxPacket(0, 1);
        }
        if (auto* p = master.allocateTxPacket()) {
            *p = 2;
            master.submitTxPacket(node.nodeId, 1);
        }
        spi(master, &node);
        if (node.peekRxPacket()) {
            ++delivered;
            node.popRxData();
        }
    }
    assert(master.peekRxPacket() && delivered > 100);
}
} // namespace

void testWireless() {
    narrowFrames();
    saturatedReceiver();
    Simulation s;
    s.run(5000);
    assert(s.left.nodeId == s.right.nodeId);
    assert(s.root.find(201) && s.root.find(202) && s.root.find(203));
    assert(s.root.find(201) != s.root.find(202));
    s.loss = 10;
    for (auto* tile : {&s.left, &s.right}) {
        auto* data = tile->allocateTxPacket();
        assert(data);
        std::memcpy(data, s.payload, sizeof(s.payload));
        data[0] = tile == &s.left ? 201 : 202;
        tile->submitTxPacket(0, sizeof(s.payload));
    }
    assert(s.root.send(s.root.find(201), s.payload, kMaxDataSize));
    assert(s.root.send(s.root.find(202), s.payload, 17));
    assert(s.root.send(s.root.find(203), s.payload, 1));
    s.run(4000);
    assert(s.received[0] == 1 && s.received[1] == 1);
    s.check(s.left, kMaxDataSize);
    s.check(s.right, 17);
    s.check(s.direct, 1);

    // A late timer must suppress transmission until a fresh schedule arrives.
    s.slip = true;
    assert(s.root.send(s.root.find(201), s.payload, 25));
    s.run(100);
    s.slip = false;
    s.run(500);
    s.check(s.left, 25);

    // Saturate one route through several sequence wraps. Drain slowly at
    // the tile and verify that no message is duplicated or reordered.
    unsigned sent = 0, drained = 0;
    for (unsigned i = 0; i < 40000 && drained < 64; ++i) {
        s.payload[0] = sent;
        if (sent < 64 && s.root.send(s.root.find(201), s.payload, kMaxDataSize)) ++sent;
        s.run(1);
        if (i % 100 == 0) {
            if (auto* p = s.left.peekRxPacket()) {
                assert(dataSize(p) == kMaxDataSize && p->master.data[0] == drained);
                assert(!std::memcmp(p->master.data + 1, s.payload + 1, kMaxDataSize - 1));
                s.left.popRxData();
                ++drained;
            }
        }
    }
    assert(sent == 64 && drained == sent);
    s.payload[0] = 0;
    s.loss = 0;
    s.plugged = false;
    s.run(5000);
    assert(!s.root.find(201) && s.root.find(202));
    s.left.init(204);
    s.plugged = true;
    s.run(5000);
    assert(s.root.find(204) && !s.left.peekRxPacket());
    assert(s.root.send(s.root.find(204), s.payload, kMaxDataSize));
    s.run(6);
    s.online = false;
    s.run(6000);
    assert(!s.root.find(204) && s.root.find(202));
    s.online = true;
    s.run(8000);
    assert(s.root.find(204) && !s.left.peekRxPacket());
    s.connected = false;
    s.run(5000);
    assert(!s.root.find(204) && !s.root.find(202) && s.root.find(203));
    s.controller.wired.reset();
    s.connected = true;
    s.run(5000);
    assert(s.root.find(204) && s.root.find(202));
    assert(s.root.send(s.root.find(204), s.payload, 33));
    s.run(500);
    s.check(s.left, 33);
}
} // namespace microbus::test
