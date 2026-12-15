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
    uint32_t time = 0, nextRadio = 0;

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
    void radio(uint32_t boundary) {
        Payload out{}, reply{};
        bool sending = bridge.beginRadio(out, boundary);
        transmissions += sending;
        unsigned replies = 0;
        Board* sender = nullptr;
        for (auto* board : {&left, &right}) {
            if (board->role() != Role::Agent) continue;
            Payload tx{};
            if (board->beginRadio(tx, boundary)) {
                ++uplinks;
                // Only an unsolicited wake request can contend with the master.
                if (sending) {
                    assert(compact::type(tx) == PacketType::NewNodeRequest);
                    continue;
                }
                sender = board;
                reply = tx;
                ++replies;
            } else {
                board->receiveRadio(sending ? &out : nullptr, boundary);
            }
        }
        if (!sending) bridge.receiveRadio(replies == 1 ? &reply : nullptr, boundary);
        if (sending) {
            while (bridge.nextBurstPacket(out)) {
                ++transmissions;
                for (auto* board : {&left, &right}) {
                    board->service();
                    board->receiveRadio(&out, boundary);
                }
            }
        } else if (replies == 1) {
            while (sender->nextBurstPacket(reply)) {
                ++uplinks;
                bridge.service();
                bridge.receiveRadio(&reply, boundary);
            }
        }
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
            // SPI advances in 500 us steps. Run RF at its own boundaries
            // even when the two periods have no integer ratio.
            if (!nextRadio) nextRadio = time;
            while (int32_t(time - nextRadio) >= 0) {
                radio(nextRadio);
                nextRadio += bridge.remainingUs(nextRadio);
            }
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

void compactRadioTest() {
    BoardFrame packet{}, decoded{};
    Payload bytes{};
    setVersionAndType(&packet, PacketType::MasterData);
    packet.master.dstNodeId = 2;
    packet.master.wirelessDstNodeId = WirelessBuffers::routes;
    packet.txSeqNum = 254;
    setDataSize(&packet, BoardFrame::capacity);
    for (unsigned i = 0; i < packet.capacity; ++i) packet.master.data[i] = i;
    // Exhaust all combinations, including repeated owners and join slots.
    const NodeId owners[] = {kMasterNode, 1, 2, kUnallocatedNode};
    for (unsigned schedule = 0; schedule < 256; ++schedule) {
        for (unsigned i = 0; i < packet.slots; ++i) {
            const auto owner = owners[(schedule >> (i * 2)) & 3];
            packet.master.nextTxNodeId[i] = owner;
            packet.master.nextTxNodeAckSeqNum[i] = owner == 1 ? 254 : owner == 2 ? 0 : kNoSeq;
        }
        encode(bytes, packet);
        assert(bytes[3] == schedule);
        assert(!decode(decoded, &bytes, false));
        assert(decode(decoded, &bytes, true));
        assert(decoded.txSeqNum == 254 && dataSize(&decoded) == packet.capacity);
        assert(!std::memcmp(&packet.master, &decoded.master, sizeof(packet.master)));
    }
    auto invalid = bytes;
    invalid[0] |= 31;
    assert(!decode(decoded, &invalid, true));
    invalid = bytes;
    invalid[2] &= ~compact::lead;
    assert(!decode(decoded, &invalid, true));
    invalid = bytes;
    compact::grantShortReply(invalid);
    assert(compact::shortReply(invalid) && decode(decoded, &invalid, true));
    assert(decoded.master.dstNodeId == 2);
    invalid[2] &= ~compact::lead;
    assert(!compact::unpack(decoded, invalid, true, true));
    assert(!decode(decoded, &invalid, true));

    packet = {};
    setVersionAndType(&packet, PacketType::NodeData);
    packet.node.srcNodeId = 1;
    packet.node.srcWirelessNodeId = control;
    packet.node.ackSeqNum = 254;
    packet.node.bufferLevel = 4;
    setDataSize(&packet, Change::length);
    std::memset(packet.node.data, 42, Change::length);
    encode(bytes, packet);
    assert(!decode(decoded, &bytes, true));
    assert(decode(decoded, &bytes, false));
    assert(!std::memcmp(&packet.node, &decoded.node, sizeof(packet.node)));
    assert(dataSize(&decoded) == Change::length);

    // A continuation cannot masquerade as a lead or change direction.
    compact::pack(bytes, packet, true);
    assert(!decode(decoded, &bytes, false));
    assert(!compact::unpack(decoded, bytes, true, true));
    assert(compact::unpack(decoded, bytes, false, true));
    assert(decoded.node.srcNodeId == 1 && decoded.node.srcWirelessNodeId == control);
    assert(!std::memcmp(packet.node.data, decoded.node.data, Change::length));
    bytes[0] = uint8_t(PacketType::NodeEmpty) << 5;
    assert(!compact::unpack(decoded, bytes, false, true));
}

// Isolate half-duplex scheduling from the wired buses and daemon. Use the
// board's actual radio profile, including passive discovery and idle pauses.
void radioSchedulingTest() {
    using Profile = WirelessBuffers;
    Board controller, peer;
    controller.select(Role::Controller, 100);
    peer.select(Role::Agent, 101);
    auto& master = controller.controller().radio;
    auto& agent = peer.agent().radio;
    unsigned tick = 0;
    uint32_t next = 0;
    bool dropReply = false;
    unsigned fade = 0;
    uint32_t fadeUntil = 0;
    auto step = [&] {
        Payload down{}, up{};
        ++tick;
        const auto boundary = next;
        const bool sending = controller.beginRadio(down, boundary);
        next += controller.remainingUs(boundary);
        const bool replying = peer.radioDue(boundary) && peer.beginRadio(up, boundary);
        if (!sending) {
            const bool drop = replying && dropReply && compact::type(up) == PacketType::NodeData;
            if (drop) dropReply = false;
            const bool blocked = fade || boundary < fadeUntil;
            controller.receiveRadio(replying && !drop && !blocked ? &up : nullptr, boundary);
            if (fade) --fade;
        }
        if (!replying) peer.receiveRadio(sending ? &down : nullptr, boundary);
    };
    while (tick < 5000) step();
    assert(valid(agent.nodeId));

    // Lose one response. The empty ACK while waiting to retry must keep
    // the controller awake, even when the request itself has been ACKed.
    for (unsigned request = 0; request < 32; ++request) {
        const auto start = tick;
        auto* data = master.allocateTxPacket();
        assert(data);
        *data = request;
        master.submitTxPacket(agent.nodeId, 1, 2);
        while (!agent.peekRxPacket() && tick - start < 32) step();
        assert(agent.peekRxPacket() && agent.peekRxPacket()->master.data[0] == request);
        agent.popRxData();
        for (int i = 0; i < 3; ++i) step();
        auto* reply = agent.allocateTxPacket();
        assert(reply);
        *reply = request;
        agent.submitTxPacket(0, 1, 2);
        dropReply = request == 15;
        // The request was already acknowledged. A short fade can hide
        // both the first response and the agent's queue-depth reports.
        auto& slot = controller.controller().slot;
        const auto extended = slot.extendedPolls;
        if (request == 24) fade = 4;
        // Outlast the continuous recovery polls. A full passive pause
        // here would hold up the queued response by another half second.
        const auto beforeFade = next;
        if (request == 27) fadeUntil = next + (slot.recoverySlots + 2) * BoardFrame::slotUs;
        // A longer loss should consume four quick polls and still reach
        // the original polling deadline without starting a second pause.
        if (request == 28)
            fadeUntil = next + (slot.pauseSlots + slot.recoverySlots - 12) * BoardFrame::slotUs;
        const unsigned timeout = request == 28 ? slot.pauseSlots + slot.recoverySlots + 32 : 64;
        unsigned retries = 0;
        while (!master.peekRxPacket() && tick - start < timeout) {
            step();
            if (request == 28 && slot.retries > retries) {
                assert(slot.retries == retries + 1);
                assert(slot.span == (slot.firstWait << retries));
                ++retries;
            }
        }
        if (request == 28) {
            assert(retries == slot.retryCount);
            assert(next >= fadeUntil && next - fadeUntil < 32 * BoardFrame::slotUs);
            assert(slot.retries == 0);
        }
        if (request == 24) {
            assert(!fade && slot.extendedPolls > extended);
            assert(slot.replyTurns >= slot.missedTurns && slot.missedTurns >= 4);
        }
        if (request == 27) {
            assert(next >= fadeUntil);
            assert(next - beforeFade < slot.pauseSlots * BoardFrame::slotUs);
        }
        assert(!dropReply && master.peekRxPacket() && master.peekRxPacket()->node.data[0] == request);
        master.popRxData();
        for (int i = 0; i < 3; ++i) step();
    }

    // Lose a lead and then a middle packet. Drain between arrivals as
    // on the board. Ensure retries never publish duplicate or stale data.
    constexpr unsigned slots = 10000;
    unsigned sent = 0, delivered = 0, lost = 0, shortTurns = 0;
    bool queued = false, advertised = false, recovered = false, missed = false;
    for (unsigned i = 0; i < slots; ++i) {
        while (master.txBufferedFor(agent.nodeId) < Profile::radioMasterTx) {
            auto* data = master.allocateTxPacket();
            assert(data);
            std::memset(data, uint8_t(sent++), BoardFrame::capacity);
            master.submitTxPacket(agent.nodeId, BoardFrame::capacity, 2);
        }
        Payload down{}, up{};
        ++tick;
        const auto boundary = next;
        const bool sending = controller.beginRadio(down, boundary);
        next += controller.remainingUs(boundary);
        const bool replying = peer.radioDue(boundary) && peer.beginRadio(up, boundary);
        assert(!sending || !replying);
        if (missed) {
            assert(!replying);
            missed = false;
        }
        if (!sending) {
            if (next - boundary == Profile::ackSlotUs) {
                ++shortTurns;
                if (replying) {
                    assert(peer.remainingUs(boundary) == int32_t(Profile::ackSlotUs));
                    const auto cutoff = next - Profile::guardUs - Profile::ackBudgetUs;
                    assert(peer.canTransmit(cutoff - 1, Profile::ackBudgetUs));
                    assert(!peer.canTransmit(cutoff, Profile::ackBudgetUs));
                    assert(compact::type(up) == PacketType::NodeEmpty);
                    assert(!peer.hasBurstCapacity());
                    if (queued && !recovered) {
                        assert(up[4] == 1);
                        advertised = true;
                    }
                }
            } else if (replying && compact::type(up) == PacketType::NodeData) {
                assert(advertised && next - boundary == BoardFrame::slotUs);
            }
            controller.receiveRadio(replying ? &up : nullptr, boundary);
            if (auto* p = master.peekRxPacket()) {
                assert(advertised && !recovered && p->node.data[0] == 77);
                master.popRxData();
                recovered = true;
            }
            continue;
        }
        if (i > 500 && !queued && compact::shortReply(down)) {
            // A reply becomes available after the controller chose a short turn.
            auto* reply = agent.allocateTxPacket();
            assert(reply);
            *reply = 77;
            agent.submitTxPacket(0, 1, 2);
            queued = true;
        }
        const auto cutoff = boundary + BoardFrame::slotUs - Profile::guardUs - Profile::firstPacketUs;
        assert(controller.canTransmit(cutoff - 1, Profile::firstPacketUs));
        assert(!controller.canTransmit(cutoff, Profile::firstPacketUs));
        unsigned index = 0;
        do {
            assert(index < Profile::burstPackets);
            assert(bool(down[2] & compact::lead) == (index == 0));
            if (i > 100 && lost < 2 && index == lost &&
                (lost == 0 ? compact::shortReply(down) : i > 200)) {
                missed = lost == 0;
                ++lost;
            } else {
                peer.receiveRadio(&down, boundary + index * Profile::packetUs);
            }
            if (auto* packet = agent.peekRxPacket()) {
                assert(packet->master.data[0] == uint8_t(delivered));
                ++delivered;
                agent.popRxData();
            }
            ++index;
        } while (controller.nextBurstPacket(down));
    }
    std::printf("Radio downlink deliveries in %u slots: %u\n", slots, delivered);
    assert(shortTurns > slots * 4 / 10 && recovered);
    assert(lost == 2 && delivered >= slots * Profile::burstPackets * 42 / 100);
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
    // Membership expiry scales with radio slot length. Allow one idle
    // poll after expiry for the controller to reap the disconnected node.
    constexpr auto expiry = ttlTick(BoardFrame::slotUs) * kMasterMaxTtl + 550000;

    pump(6000);
    assert(sim.port.net.find(502) && sim.port.net.find(505));
    sim.powered[1] = false;
    pump(expiry / 500);
    assert(!sim.port.net.find(505));
    auto frames = sim.transmissions + sim.uplinks;
    pump(6000);
    const auto idle = sim.transmissions + sim.uplinks - frames;
    std::printf("Idle frames in 3s with one agent: %u\n", idle);
    assert(idle > 0 && idle < 90 && sim.port.net.find(502));
    sys.daemon.updateConnectedBoards();
    // Send a real FieldProtocol command immediately after a long pause starts.
    auto& slot = sim.bridge.controller().slot;
    for (unsigned n = 0; n < 3000 && slot.pause < slot.pauseSlots - 20; ++n) pump(1);
    assert(slot.pause >= slot.pauseSlots - 20);
    const auto start = sim.time;
    uint32_t seconds = 60;
    sys.daemon.setFields(sim.port.net.find(502), 0, 1, reinterpret_cast<uint8_t*>(&seconds), 4);
    for (unsigned n = 0; n < 200 && !power.requested; ++n) pump(1);
    assert(power.requested == seconds && sim.time - start < 100000);
    assert(!power.poll(sim.time / 1000));
    pump(500);
    assert(power.poll(sim.time / 1000) == seconds);
    sim.powered[0] = false;
    pump(expiry / 500);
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
    pump(expiry / 500);
    sim.powered[0] = false;
    pump(700);
    sim.tiles[2].reset();
    sim.tiles[3].reset();
    sim.powered[0] = true;
    for (unsigned i = 0; i < expiry / 500 + 4000; ++i) {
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
    compactRadioTest();
    radioSchedulingTest();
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
    constexpr uint32_t due = start + BoardFrame::slotUs;
    // Test admission across timer rollover, including the final guard.
    const auto lastRefill = due - WirelessBuffers::guardUs - WirelessBuffers::fifoDrainUs;
    assert(board.canTransmit(lastRefill - 1, WirelessBuffers::fifoDrainUs));
    assert(!board.canTransmit(lastRefill, WirelessBuffers::fifoDrainUs));
    constexpr auto running = WirelessBuffers::runningDrainUs;
    const auto cutoff = due - WirelessBuffers::guardUs - running;
    assert(board.canTransmit(cutoff - 1, running));
    assert(!board.canTransmit(cutoff, running));
    assert(!board.canTransmit(due - WirelessBuffers::guardUs, 0));
    assert(!board.radioDue(due - 1));
    assert(board.radioDue(due));
    assert(!board.beginRadio(out, due + 4 * BoardFrame::slotUs));
    assert(!board.radioDue(due + 4 * BoardFrame::slotUs + 1));
    assert(board.radioDue(due + 5 * BoardFrame::slotUs));
    board.select(d.observe(1100000, false, false), 123);
    assert(board.role() == Role::Agent && board.agent().radio.nodeId == kUnallocatedNode);

    WirelessSim sim;
    multiNodeTest(sim, false, 5, 1);
    assert(sim.tiles[2].nodeId == sim.tiles[4].nodeId ||
           sim.tiles[2].nodeId == sim.tiles[5].nodeId);
}
