#include "fieldprotocol/test/testFullSystem.hpp"
#include "wireless/board.hpp"
#include <cassert>

namespace {
using namespace microbus;
using namespace microbus::wireless;

struct RootPort : fp::FpInterface {
    Network<5> net;
    uint8_t* allocateTxPacket() override { return net.wired.allocateTxPacket(); }
    void submitTxPacket(uint8_t id, uint16_t n) override { net.submitTxPacket(id, n); }
    uint8_t* peekRxPacket(uint16_t& n, uint8_t& id) override { return net.peek(n, id); }
    bool popRxPacket() override { return net.wired.popRxData(); }
};

Packet copyFrame(Packet* p) {
    Packet frame{};
    if (p) std::memcpy(&frame, p, kHeaderSize + dataSize(p));
    return frame;
}
template <typename MasterLink, typename... Nodes>
uint8_t spi(MasterLink& master, Nodes&... nodes) {
    Packet *tx, *rx;
    master.updateTimeUs(500);
    master.fullDuplexBeginSlot(&tx, &rx, false);
    auto out = copyFrame(tx);
    auto freed = master.fullDuplexEndSlot();
    unsigned replies = 0;
    *rx = {};
    auto step = [&](auto& node) {
        Packet *reply = nullptr, *in;
        node.updateTimeUs(500);
        node.fullDuplexBeginSlot(&reply, &in, false);
        if (reply) *rx = ++replies == 1 ? copyFrame(reply) : Packet{};
        node.fullDuplexEndSlot();
        *in = out;
    };
    (step(nodes), ...);
    return freed;
}

struct WirelessSim : RealMicrobusSim {
    RootPort port;
    Board bridge, left, right;
    Detector detector[3];
    SimNode tiles[6]{};
    MicrobusNodeInterface interfaces[6]{};
    uint32_t time = 0;

    const char* name() const override { return "WIRELESS"; }
    void initNetwork(const bool active[]) override {
        usbMockInitNetwork();
        port.net.init(0, 4);
        for (unsigned i = 1; i <= 5; ++i) {
            assert(active[i]);
            tiles[i].init(500 + i);
            interfaces[i].node = &tiles[i];
        }
    }
    fp::FpInterface& masterNodeBusItf() override { return port; }
    fp::FpInterface& nodeBusItf(uint32_t n) override { return interfaces[n]; }
    uint8_t logicalId(uint32_t n) override { return port.net.find(500 + n); }
    fp::ConnectedNodesFn connectedNodesFn() override {
        return [this](uint8_t (&mask)[kMaxNodes / 8]) { port.net.connected(mask); };
    }
    void radio() {
        auto& c = bridge.controller();
        Payload out{}, reply{};
        bool sending = c.slot.begin(c.radio, out);
        unsigned replies = 0;
        for (auto* board : {&left, &right}) {
            auto& agent = board->agent();
            Payload tx{};
            if (agent.slot.begin(agent.radio, tx, time)) {
                assert(!sending);
                reply = tx;
                ++replies;
            } else {
                agent.slot.receive(agent.radio, sending ? &out : nullptr, time);
            }
        }
        if (!sending) c.slot.receive(c.radio, replies == 1 ? &reply : nullptr);
    }
    void step(System& sys, bool[]) override {
        time += 500;
        bridge.select(detector[0].observe(time, true, true), 100);
        left.select(detector[1].observe(time, false, false), 101);
        right.select(detector[2].observe(time, false, false), 102);
        auto& master = port.net.wired;
        auto freed = bridge.role() == Role::Controller
            ? spi(master, tiles[1], bridge.controller().wired) : spi(master, tiles[1]);
        if (left.role() == Role::Agent && right.role() == Role::Agent) {
            if (time % BoardFrame::slotUs == 0) radio();
            if (valid(left.agent().radio.nodeId)) spi(left.agent().wired, tiles[2], tiles[3]);
            if (valid(right.agent().radio.nodeId)) spi(right.agent().wired, tiles[4], tiles[5]);
        }
        bridge.service();
        left.service();
        right.service();
        usbMockTransferAllTxToRx();
        networkSimDetail::driveMasterAndNodes(sys, port.net.applicationCredits(freed));
    }
};
} // namespace

void testWirelessSystem() {
    Packet probe{};
    setVersionAndType(&probe, PacketType::NodeEmpty);
    assert(!Detector::isMasterFrame(probe, true));
    setVersionAndType(&probe, PacketType::MasterEmpty);
    assert(!Detector::isMasterFrame(probe, false));
    assert(Detector::isMasterFrame(probe, true));
    Detector d;
    assert(d.observe(200000, false, false) == Role::Listening);
    assert(d.observe(250000, false, false) == Role::Agent);
    assert(d.observe(250100, true, false) == Role::Listening);
    for (unsigned i = 1; i <= 3; ++i) d.observe(250100 + i * 500, true, true);
    assert(d.role == Role::Controller);
    assert(d.observe(510000, true, false) == Role::Listening);
    assert(d.observe(759999, false, false) == Role::Listening);
    assert(d.observe(760000, false, false) == Role::Agent);
    Board board;
    board.select(d.role, 123);
    assert(board.role() == Role::Agent);
    board.select(d.observe(760500, true, false), 123);
    assert(board.role() == Role::Listening);
    for (unsigned i = 1; i <= 3; ++i)
        board.select(d.observe(760500 + i * 500, true, true), 123);
    assert(board.role() == Role::Controller);
    assert(board.controller().wired.nodeId == kUnallocatedNode);
    board.select(d.observe(1100000, false, false), 123);
    assert(board.role() == Role::Agent && board.agent().radio.nodeId == kUnallocatedNode);

    WirelessSim sim;
    multiNodeTest(sim, false, 5, 1);
    assert(sim.tiles[2].nodeId == sim.tiles[4].nodeId ||
           sim.tiles[2].nodeId == sim.tiles[5].nodeId);
}
