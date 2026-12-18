#include "espWiredHost.hpp"
#include "wifiLink.hpp"
#include "esp32/wireFrame.hpp"
#include "wirelessSpi.hpp"
#include <cassert>
#include <cstdio>

using namespace microbus;
using namespace microbus::wireless;

namespace {
// Bit-at-a-time reference independent of the C3's word tables.
uint16_t reference(const esp32::WireFrame& frame, bool ones) {
    uint16_t state = ones ? 0xffff : 0;
    for (unsigned i = 0; i < kDmaBytes; ++i) {
        state ^= frame.bytes[i] << 8;
        for (int j = 0; j < 8; ++j)
            state = (state << 1) ^ (state & 0x8000 ? 7 : 0);
    }
    return state;
}

void checkCodec() {
    esp32::WireCodec codec;
    codec.init();
    for (bool seed : {false, true}) {
        for (unsigned n = 0; n <= kMaxDataSize; ++n) {
            Packet p{}, decoded{};
            setVersionAndType(&p, n ? PacketType::NodeData : PacketType::NodeEmpty);
            setDataSize(&p, n);
            p.node.srcNodeId = 3;
            for (unsigned i = 0; i < n; ++i) p.node.data[i] = i+n;
            esp32::WireFrame frame{};
            codec.encode(&p, frame, seed);
            p.node.ackSeqNum = 255-n;
            codec.refreshAck(frame, p.node.ackSeqNum);
            const auto crc = reference(frame, seed);
            assert(frame.bytes[kDmaBytes] == (crc >> 8));
            assert(frame.bytes[kDmaBytes+1] == (crc & 255));
            assert(frame.bytes[0] == p.txSeqNum && frame.bytes[1] == p.protocolVersionAndPacketType);
            bool learned = !seed;
            assert(!codec.decode(frame, decoded, learned, false));
            assert(codec.decode(frame, decoded, learned, true) && learned == seed);
            assert(!std::memcmp(&decoded, &p, kDmaBytes));
            frame.bytes[n] ^= 0x40;
            assert(!codec.decode(frame, decoded, learned, false));
        }
    }
}


}

int main() {
    checkCodec();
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
    tilewifi::Datagram up[4]{}, down[4]{};
    unsigned ticks = 0;
    bool outage = false;
    unsigned received = 0;
    bool corrupt = false;
    unsigned damaged = 0;
    auto advance = [&](unsigned count) {
        while (count--) {
            ++ticks;
            if (ticks % 2 == 0) {
                root.updateTimeMs(ticks / 4);
                wiredHost.step(root.wired, host.controller().wired);
                if (valid(remote.agent().radio.nodeId)) spi(remote.agent().wired, sensor);
            }
            if (ticks % 3 == 0) {
                auto i = ticks / 3 % 4;
                auto fromHost = down[i], fromRemote = up[i];
                if (corrupt && fromHost.present && fromHost.length == sizeof(fromHost.frame)) {
                    fromHost.frame[25] ^= 0x40;
                    assert(!fromHost.valid());
                    corrupt = false;
                    ++damaged;
                }
                if (outage) fromHost = fromRemote = {};
                WifiLink::tick(host, 750, fromRemote, down[i]);
                WifiLink::tick(remote, 750, fromHost, up[i]);
            }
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
                if (auto data = sensor.allocateTxPacket()) {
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
    // and force a retransmit of a damaged full-size data frame.
    corrupt = true;
    auto start = ticks;
    unsigned sent = received;
    while (received < 516 && ticks - start < 40000) {
        for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = i + sent;
        if (sent < 516 && root.send(root.find(501), bytes, sizeof(bytes))) ++sent;
        advance(1);
    }
    std::printf("Simulated payload each way: %u bytes/s, 3 ms one-way delay\n",
                512u * kMaxDataSize * 4000 / (ticks - start));
    assert(received == 516 && damaged == 1);
    outage = true;
    advance(16000);
    assert(!root.find(501));
    outage = false;
    advance(8000);
    assert(root.find(501) && root.find(101));
    for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = i + received;
    assert(root.send(root.find(501), bytes, sizeof(bytes)));
    advance(400);
    assert(received == 517);
}
