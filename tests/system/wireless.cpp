#include "fieldprotocol/test/testFullSystem.hpp"
#include "Libraries/wireless.h"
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
    bool lowPower = false;
    Power settings[2]{};
    uint32_t wakeAt[2]{};
    unsigned transmissions = 0;
    void selectAgent(Board& b, unsigned i) {
        if (wakeAt[i]) {
            if (time < wakeAt[i]) return;
            wakeAt[i] = 0;
            ++settings[i].wakes;
        }
        if (b.role() != Role::Agent) settings[i].begin(time);
        b.select(detector[i + 1].observe(time, false, false), 101 + i,
                 lowPower ? &settings[i] : nullptr);
        if (lowPower && b.role() == Role::Agent) {
            if (auto seconds = settings[i].poll(time, b.agent().drained())) {
                wakeAt[i] = time + seconds * 1000000u;
                b.select(Role::Listening, 0);
            }
        }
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
                assert(!sending);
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
void sleepTest() {
    WirelessSim sim;
    sim.lowPower = true;
    System sys;
    buildSystem(sys, sim, false, 5);
    sys.daemon.init(sim.daemonItf(), [&] { sys.pump(); });
    auto pump = [&](unsigned n) { while (n--) sys.pump(); };
    pump(4000);
    sys.daemon.updateConnectedBoards();
    for (unsigned i = 0; i < 2; ++i) {
        const auto id = sim.port.net.find(101 + i);
        assert(id);
        bool found = false;
        for (auto& b : sys.daemon.board) {
            if (b && b->nodeId == id) {
                assert(b->boardInfo.boardName == "wireless");
                assert(b->tables[0]->fields[0].name == "sleep_seconds");
                found = true;
            }
        }
        assert(found);
        uint32_t seconds = i ? 600 : 60;
        sys.daemon.setFields(id, 0, 1, reinterpret_cast<uint8_t*>(&seconds), 4);
        pump(1200);
        assert(sim.wakeAt[i] && sim.settings[i].requested == seconds);
    }
    pump(5000);
    const auto before = sim.transmissions;
    pump(10000);
    assert(sim.transmissions == before);
    sys.daemon.updateConnectedBoards();
    // Skip the quiet remainder without running a minute of empty SPI slots.
    sim.time = sim.wakeAt[0];
    pump(6000);
    assert(sim.port.net.find(101) && !sim.port.net.find(102));
    sys.daemon.updateConnectedBoards();
    uint32_t count = 0;
    sys.daemon.getFields(sim.port.net.find(101), 3, 1, reinterpret_cast<uint8_t*>(&count), 4);
    assert(count == 1);
    sys.daemon.deleteFieldProtocol();

    Power unattended;
    unattended.fallback = 300;
    unattended.awakeSeconds = 10;
    unattended.begin(0);
    assert(!unattended.poll(10000000, false));
    assert(unattended.poll(12000000, false) == 300);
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
    sleepTest();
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
