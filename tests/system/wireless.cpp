#include "fieldprotocol/test/testFullSystem.hpp"
#include "Libraries/wireless.h"
#include "Libraries/batteryPowerFields.hpp"
#include <cassert>
#include <cstdio>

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
    uint32_t assertions = 0;
    fp::FieldEntry diagnostic{&assertions, "assert_count", 1, fp::FieldDataType::Uint, 4, fp::FieldFlags::Gettable};
    fp::FieldTable diagnostics{&diagnostic, 1};
    bool exposeAgents = false;
    bool powered[2]{true, true};
    unsigned transmissions = 0, uplinks = 0;
    void selectAgent(Board& b, unsigned i) {
        const auto role = powered[i] ? detector[i + 1].observe(time, false, false) : Role::Listening;
        b.select(role, 101 + i, exposeAgents ? &diagnostics : nullptr);
    }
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
        Payload out{}, reply{};
        bool sending = bridge.beginRadio(out, time);
        transmissions += sending;
        unsigned replies = 0;
        for (auto* board : {&left, &right}) {
            if (board->role() != Role::Agent) continue;
            Payload tx{};
            if (board->beginRadio(tx, time)) {
                ++uplinks;
                // Only an unsolicited wake request can contend with the master.
                if (sending) {
                    assert((tx[0] & 15) == uint8_t(PacketType::NewNodeRequest));
                    continue;
                }
                reply = tx;
                ++replies;
            } else {
                board->receiveRadio(sending ? &out : nullptr, time);
            }
        }
        if (!sending) bridge.receiveRadio(replies == 1 ? &reply : nullptr, time);
    }
    void step(System& sys, bool[]) override {
        time += 500;
        port.net.updateTimeMs(time / 1000);
        bridge.select(detector[0].observe(time, true, true), 100);
        selectAgent(left, 0);
        selectAgent(right, 1);
        auto& master = port.net.wired;
        auto freed = bridge.role() == Role::Controller
            ? spi(master, tiles[1], bridge.controller().wired) : spi(master, tiles[1]);
        if (bridge.role() == Role::Controller) {
            if (time % BoardFrame::slotUs == 0) radio();
            if (left.role() == Role::Agent && valid(left.agent().radio.nodeId)) spi(left.agent().wired, tiles[2], tiles[3]);
            if (right.role() == Role::Agent && valid(right.agent().radio.nodeId)) spi(right.agent().wired, tiles[4], tiles[5]);
        }
        bridge.service();
        left.service();
        right.service();
        usbMockTransferAllTxToRx();
        networkSimDetail::driveMasterAndNodes(sys, port.net.applicationCredits(freed));
    }
};
void batteryTest() {
    battery::Power power;
    power.begin(UINT32_MAX - 100);
    power.requested = 60;
    assert(!power.poll(UINT32_MAX - 100));
    assert(!power.poll(148));
    assert(power.poll(149) == 60);
    power.resume(150, battery::Power::Button);
    assert(!power.requested && power.wakes == 1 && power.lastAwakeMs == 250);
    power.requested = 5;
    assert(!power.poll(200));
    power.requested = 0;
    assert(!power.poll(500));
    power.untilButton = true;
    assert(!power.poll(600));
    assert(!power.poll(850, true));
    assert(power.poll(2600, true) == battery::Power::buttonOnly);
    power.resume(2601, battery::Power::Button);
    assert(!power.untilButton && !power.poll(3000));
    power.fallback = 600;
    power.awakeSeconds = 10;
    const auto record = battery::Power::record(power.settings());
    power = {};
    power.restoreRecord(record);
    power.restoreRecord(record ^ 1);
    power.begin(0);
    assert(!power.poll(9999) && !power.poll(10000));
    assert(power.poll(10250) == 600);
    power.resume(10251, battery::Power::Timer);
    assert(power.wakes == 1 && !power.poll(10252));
    assert(!power.poll(20251) && power.poll(20501) == 600);
    power.resume(20502, battery::Power::Failure);
    assert(power.wakes == 1 && !power.poll(20503));
}

void idleTest() {
    WirelessSim sim;
    sim.exposeAgents = true;
    System sys;
    buildSystem(sys, sim, false, 5);
    battery::Power power;
    battery::PowerFields fields{power};
    fp::BoardInfo info{"battery", "battery", 502, 0};
    const fp::FieldTable* table = &fields.table;
    sys.nodes[2]->init(sim.nodeBusItf(2), info, &table, 1);
    sys.daemon.init(sim.daemonItf(), [&] { sys.pump(); });
    auto pump = [&](unsigned n) { while (n--) sys.pump(); };
    pump(6000);
    assert(sim.port.net.find(502) && sim.port.net.find(505));
    sim.powered[1] = false;
    pump(6000);
    assert(!sim.port.net.find(505));
    auto frames = sim.transmissions + sim.uplinks;
    pump(6000);
    const auto idle = sim.transmissions + sim.uplinks - frames;
    std::printf("Idle frames in 3s with one agent: %u\n", idle);
    assert(idle > 0 && idle < 90 && sim.port.net.find(502));
    sys.daemon.updateConnectedBoards();
    // Send a real FieldProtocol command immediately after a long pause starts.
    auto& slot = sim.bridge.controller().slot;
    for (unsigned n = 0; n < 3000 && slot.pause < 480; ++n) pump(1);
    assert(slot.pause >= 480);
    const auto start = sim.time;
    uint32_t seconds = 60;
    sys.daemon.setFields(sim.port.net.find(502), 0, 1, reinterpret_cast<uint8_t*>(&seconds), 4);
    for (unsigned n = 0; n < 200 && !power.requested; ++n) pump(1);
    assert(power.requested == seconds && sim.time - start < 100000);
    assert(!power.poll(sim.time / 1000));
    pump(500);
    assert(power.poll(sim.time / 1000) == seconds);
    sim.powered[0] = false;
    pump(6000);
    frames = sim.transmissions + sim.uplinks;
    pump(4000);
    assert(sim.transmissions + sim.uplinks == frames);
    power.resume(sim.time / 1000, battery::Power::Button);
    for (unsigned i = 2; i <= 5; ++i) sim.tiles[i].reset();
    sim.powered[0] = sim.powered[1] = true;
    pump(6000);
    assert(sim.port.net.find(502) && sim.port.net.find(505));
    sys.daemon.updateConnectedBoards();
    uint32_t reason = 0;
    sys.daemon.getFields(sim.port.net.find(502), 5, 1, reinterpret_cast<uint8_t*>(&reason), 4);
    assert(reason == battery::Power::Button);
    // A short button press can restart the agent before its old lease expires.
    sim.powered[1] = false;
    pump(6000);
    sim.powered[0] = false;
    pump(700);
    sim.tiles[2].reset();
    sim.tiles[3].reset();
    sim.powered[0] = true;
    for (unsigned i = 0; i < 10000; ++i) {
        pump(1);
        assert(sim.bridge.controller().radio.numActiveNodes() <= 1);
    }
    assert(sim.port.net.find(101) && sim.port.net.find(502));
    sys.daemon.deleteFieldProtocol();
}
} // namespace

static void membershipCapacityTest() {
    MemberTable<3> members{};
    NetworkManager network;
    NodeQueue active{};
    uint8_t ttl[kMaxNodes]{};
    uint32_t full = 0;
    network.init(&active, &members);
    network.registerNewNode(ttl, 101, &full);
    network.registerNewNode(ttl, 102, &full);
    network.recordRxPacket(ttl, 1);
    network.recordRxPacket(ttl, 2);
    network.registerNewNode(ttl, 103, &full);
    network.recordRxPacket(ttl, 3);
    network.forget(3);
    assert(full == 1 && ttl[3] == 0);
    const auto generation = members.peers[1].generation;
    active.remove(1);
    network.forget(1);
    ttl[1] = 0;
    network.registerNewNode(ttl, 103, &full);
    network.recordRxPacket(ttl, 1);
    assert(members.peers[1].uid == 103 && members.peers[1].generation != generation);
    assert(members.peers[2].uid == 102);
}

void testWirelessSystem() {
    membershipCapacityTest();
    batteryTest();
    idleTest();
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

    // A missed RX and a long foreground stall across timer rollover must
    // leave the passive controller quiet until the next complete slot.
    Payload out{};
    constexpr uint32_t start = UINT32_MAX - 499;
    board.resetRadio(start);
    assert(board.radioDue(start));
    assert(!board.beginRadio(out, start));
    assert(!board.radioDue(499));
    assert(board.radioDue(500));
    assert(!board.beginRadio(out, 3500));
    assert(!board.radioDue(3501));
    assert(board.radioDue(4500));
    board.select(d.observe(1100000, false, false), 123);
    assert(board.role() == Role::Agent && board.agent().radio.nodeId == kUnallocatedNode);

    WirelessSim sim;
    multiNodeTest(sim, false, 5, 1);
    assert(sim.tiles[2].nodeId == sim.tiles[4].nodeId ||
           sim.tiles[2].nodeId == sim.tiles[5].nodeId);
}
