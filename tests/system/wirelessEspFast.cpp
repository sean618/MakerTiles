#include "Libraries/wireless.h"
#include "espWiredHost.hpp"
#include "wirelessSpi.hpp"
#include "controllerScan.hpp"
#include <cstdio>

using namespace microbus;
using namespace microbus::wireless;

static void checkDiscovery() {
    network::ControllerScan scan;
    scan.observe(0, "MakerTiles-F1-INVALID");
    scan.observe(1, "other");
    assert(scan.selected() < 0);
    scan.observe(2, "MakerTiles-F1-AABBCCDDEEFF");
    assert(scan.selected() == 2);
    scan.observe(3, "MakerTiles-F1-0123456789AB");
    assert(scan.selected() < 0);
}

static void checkSelectiveAck() {
    udp::Window sender{}, receiver{};
    uint32_t now = 0xfffff000;
    receiver.reset(now);
    sender.reset(now);
    uint8_t data[] = {0,1,42};
    for (int i = 0; i < 10; ++i) sender.push(1, data, sizeof data);
    udp::Datagram first{}, second{}, ack{}, retry{};
    assert(sender.prepare(first, now+=1500) && first.count == 7);
    assert(sender.prepare(second, now+=1500) && second.count == 3);
    receiver.receive(second);
    receiver.receive(second);
    assert(!receiver.front());
    assert(receiver.prepare(ack, now+=1500));
    sender.receive(ack);
    assert(sender.prepare(retry, now+=15000) && retry.count == 7);
    receiver.receive(retry);
    for (unsigned i = 0; i < 10; ++i) {
        assert(receiver.front() && receiver.front()->seq == i);
        receiver.pop();
    }
    receiver.receive(first);
    assert(!receiver.front());
    assert(receiver.prepare(ack, now+=1500));
    sender.receive(ack);
    assert(!sender.buffered());
}

static void checkAgents() {
    Board host, agents[2];
    host.select(Role::Controller, 100);
    auto& radio = host.controller().radio;
    radio.setUid(100);
    udp::Datagram hello{}, reply{}, confirm{};
    for (unsigned i = 0; i < 2; ++i) {
        agents[i].select(Role::Agent, 101+i);
        auto& link = agents[i].agent().radio;
        link.start(0, 1, 10+i);
        assert(link.send(0, hello, 2000) == 1);
        radio.receive(hello, hello.length()-1, i+2, 2000, 30+i);
        radio.receive(hello, hello.length(), i+2, 2000, 20+i);
        bool matched = false;
        for (unsigned j = 0; j < 2; ++j) {
            if (radio.send(j, reply, 4000) != i+2) continue;
            matched = true;
            assert(reply.source == 20+i);
            link.receive(reply, reply.length(), 1, 4000, 0);
            assert(link.send(0, confirm, 110000) == 1);
            radio.receive(confirm, confirm.length(), i+2, 110000, 0);
        }
        assert(matched);
    }
    assert(radio.numActiveNodes() == 2);
    for (unsigned i = 0; i < BoardFrame::window; ++i) {
        auto bytes = reserveFor(radio, 1);
        assert(bytes);
        bytes[0] = 0;
        bytes[1] = 1;
        bytes[2] = 42;
        radio.submitTxPacket(1, 3, 1);
    }
    assert(!reserveFor(radio, 1) && reserveFor(radio, 2));
    radio.expire(1200000);
    radio.receive(confirm, confirm.length(), 3, 1200001, 0);
    assert(!radio.numActiveNodes());
    radio.receive(hello, hello.length(), 3, 1200002, 44);
    radio.receive(confirm, confirm.length(), 3, 1200003, 0);
    assert(!radio.numActiveNodes());
}

int main() {
    checkDiscovery();
    checkSelectiveAck();
    checkAgents();
    WiredHost wiredHost;
    Board host, remote;
    Network<5> root;
    Node<4, 4> sensor;
    root.init(0, 4);
    host.select(Role::Controller, 100);
    uint32_t assertions = 0;
    fp::FieldEntry diagnostic{&assertions, "assert_count", 1, fp::FieldDataType::Uint,
                              4, fp::FieldFlags::Gettable};
    fp::FieldTable diagnostics{&diagnostic, 1};
    remote.select(Role::Agent, 101, &diagnostics);
    sensor.init(501);
    udp::Datagram up[12]{}, down[12]{};
    auto& hostLink = host.controller().radio;
    auto& agentLink = remote.agent().radio;
    hostLink.setUid(100);
    hostLink.onesSeed = true;
    bool aggregated = false;
    unsigned ticks = 0;
    bool outage = false;
    unsigned received = 0;
    bool drop = false;
    bool oneWay = false;
    unsigned damaged = 0;
    auto advance = [&](unsigned count) {
        while (count--) {
            ++ticks;
            if (ticks % 2 == 0) {
                root.updateTimeMs(ticks / 4);
                wiredHost.step(root.wired, host.controller().wired);
                if (valid(remote.agent().radio.nodeId)) spi(remote.agent().wired, sensor);
            }
            // The two UDP directions each have 3 ms of flight time.
            auto i = ticks % 12;
            uint32_t now = ticks * 250;
            hostLink.expire(now);
            agentLink.expire(now);
            agentLink.start(now, 1, ticks);
            if (!outage) {
                if (drop && down[i].count) {
                    drop = false;
                    ++damaged;
                } else if (down[i].version) {
                    agentLink.receive(down[i], down[i].length(), 1, now, ticks);
                }
                if (up[i].version) hostLink.receive(up[i], up[i].length(), 2, now, ticks);
            }
            up[i] = down[i] = {};
            agentLink.send(0, up[i], now);
            for (unsigned j = 0; j < WirelessBuffers::agents; ++j)
                if (hostLink.send(j, down[i], now)) break;
            aggregated |= down[i].count > 1;
            host.service();
            remote.service();
            root.service([&](NodeId id, const uint8_t* bytes, uint16_t size) {
                assert(id == root.find(501) && size == kMaxDataSize);
                for (unsigned i = 0; i < size; ++i) assert(bytes[i] == uint8_t(i + received));
                ++received;
                return true;
            });
            if (auto p = sensor.peekRxPacket()) {
                assert(dataSize(p) == kMaxDataSize);
                if (oneWay) {
                    for (unsigned i = 0; i < kMaxDataSize; ++i)
                        assert(p->master.data[i] == uint8_t(i + received));
                    ++received;
                    sensor.popRxData();
                } else if (auto data = sensor.allocateTxPacket()) {
                    std::memcpy(data, p->master.data, kMaxDataSize);
                    sensor.submitTxPacket(0, kMaxDataSize);
                    sensor.popRxData();
                }
            }
        }
    };
    advance(4000);
    assert(root.find(501) && root.find(101));
    uint8_t bytes[kMaxDataSize];
    for (unsigned n = 0; n < 4; ++n) {
        for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = i + n;
        assert(root.send(root.find(501), bytes, sizeof(bytes)));
        advance(400);
        assert(received == n + 1);
    }
    // Fill both directions through the real bridges, wrap sequence numbers
    // and force a retransmit of a lost UDP batch.
    drop = true;
    auto start = ticks;
    unsigned sent = received;
    while (received < 516 && ticks - start < 40000) {
        for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = i + sent;
        if (sent < 516 && root.send(root.find(501), bytes, sizeof(bytes))) ++sent;
        advance(1);
    }
    std::printf("Simulated payload each way: %u bytes/s, 3 ms one-way delay\n",
                512u * kMaxDataSize * 4000 / (ticks - start));
    assert(received == 516 && damaged == 1 && aggregated && agentLink.onesSeed);
    oneWay = true;
    start = ticks;
    while (received < 1028 && ticks-start < 40000) {
        for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = i + sent;
        if (sent < 1028 && root.send(root.find(501), bytes, sizeof(bytes))) ++sent;
        advance(1);
    }
    assert(received == 1028);
    std::printf("Simulated downlink: %u bytes/s, 3 ms one-way delay\n",
                512u * kMaxDataSize * 4000 / (ticks - start));
    oneWay = false;
    outage = true;
    advance(16000);
    assert(!root.find(501));
    outage = false;
    advance(8000);
    assert(root.find(501) && root.find(101));
    for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = i + received;
    assert(root.send(root.find(501), bytes, sizeof(bytes)));
    advance(400);
    assert(received == 1029);
}
