// Copyright (c) 2026 Sean Bremner
// Licensed under the MIT License. See LICENSE file for details.
#pragma once

#include "microbus/src/radio_slot.hpp"

// Forwarding runs in a single serialized service context between slot events.
// Each physical link owns its scheduling, flow control, sequences and ACKs.
namespace microbus::wireless {


// A route byte is local to one hop. Zero is direct traffic. 255 carries
// membership changes as normal, reliably ordered Microbus data.
constexpr NodeId control = kInvalidNode;
constexpr bool valid(NodeId id) { return id > 0 && id < kMaxNodes; }

// Shared-pool links reserve without a destination. Transports with
// per-peer flow control overload this operation in their own namespace.
template<class Link>
uint8_t* reserveFor(Link& link, NodeId) { return link.allocateTxPacket(); }

struct Message {
    uint8_t bytes[kMaxDataSize]{};
    uint16_t size = 0;
    NodeId route = 0;
    uint16_t offset = 0;
    bool complete() const { return size && offset == size; }

    // One in-progress message per peer. A new start supersedes any partial
    // message cancelled by a route change. Never publish a prefix.
    void append(NodeId id, const uint8_t* data, uint16_t n) {
        if (n <= 2 || !valid(id)) return;
        const auto pos = data[0], total = data[1];
        if (!pos) {
            route = id;
            size = total;
            offset = 0;
        }
        if (route != id || offset != pos || size != total ||
            size > kMaxDataSize || pos + n - 2 > size) {
            size = 0;
            return;
        }
        std::memcpy(bytes + pos, data + 2, n - 2);
        offset += n - 2;
    }

    template <typename F, typename Link>
    bool sendFragment(Link& link, NodeId peer) {
        static_assert(F::capacity >= 13 && kMaxDataSize <= 255);
        auto* out = reserveFor(link, peer);
        if (!out) return false;
        const auto n = std::min<uint16_t>(F::capacity - 2, size - offset);
        out[0] = static_cast<uint8_t>(offset);
        out[1] = static_cast<uint8_t>(size);
        std::memcpy(out + 2, bytes + offset, n);
        link.submitTxPacket(peer, n + 2, route);
        offset += n;
        return complete();
    }
};

struct Change {
    NodeId id;
    uint64_t uid; // zero withdraws a route
    uint32_t generation;

    // USB compatibility with older controllers that reserve sleeping routes.
    static constexpr uint32_t sleeping = 0x80000000u;
    static constexpr uint16_t length = 13;
    static Change read(const uint8_t* data) {
        auto entry = readNewNodeEntry(data);
        Change c{entry.nodeId, entry.uniqueId, 0};
        std::memcpy(&c.generation, data + 9, 4);
        return c;
    }
    template <typename Link>
    bool send(Link& link, NodeId peer) const {
        auto* out = reserveFor(link, peer);
        if (!out) return false;
        writeNewNodeEntry(out, {uid, id});
        std::memcpy(out + 9, &generation, 4);
        link.submitTxPacket(peer, length, control);
        return true;
    }
};

// The parent echoes each new binding through the same ordered downlink as
// commands. Only then may that ID accept commands. All packets queued for
// its previous owner necessarily precede the echo.
struct Export {
    uint32_t generation = 0;
    bool pending = false;
    bool ready = false;
    void change() {
        ++generation;
        pending = true;
        ready = false;
    }
    template <typename Link>
    void publish(Link& parent, NodeId id, uint64_t uid) {
        if (pending && Change{id, uid, generation}.send(parent, 0)) pending = false;
    }
    void accept(Change c, uint64_t uid) {
        if (uid && c.uid == uid && c.generation == generation && !pending) ready = true;
    }
};

template <typename Link>
bool sendMessage(Link& link, NodeId peer, NodeId route, const Message& msg) {
    auto* out = link.allocateTxPacket();
    if (!out) return false;
    std::memcpy(out, msg.bytes, msg.size);
    link.submitTxPacket(peer, msg.size, route);
    return true;
}

// Remote end. Local IDs are the route bytes on the radio, so two agents
// can both own local node 1 without renumbering either tile.
struct DefaultBuffers {
    static constexpr unsigned routes = kMaxNodes - 1;
    static constexpr int wiredRx = 6, wiredMasterTx = 20, wiredNodeTx = 6;
    static constexpr int radioNodeRx = 8, radioNodeTx = 8;
    static constexpr int radioMasterRx = 12, radioMasterTx = 20;
};

// The Wi-Fi bridge exchanges complete messages over independent UDP
// windows. Both transports share route binding and the wired endpoints.
template<typename F, typename Buffers>
struct RadioLinks {
    using Remote = Node<Buffers::radioNodeRx, Buffers::radioNodeTx, F>;
    template<unsigned N>
    using Host = Master<Buffers::radioMasterRx, F, Buffers::radioMasterTx, N + 1>;
};

template <typename F = RadioFrame, typename Buffers = DefaultBuffers>
class Agent {
    static_assert(!compactRadio<F> || Buffers::routes < compact::controlRoute);
    static constexpr NodeId slots = Buffers::routes + 1;
    static bool localId(NodeId id) { return id > 0 && id < slots; }
    struct Local {
        uint32_t observed = 0;
        Export binding;
    };
    std::array<Local, slots> local_{};
    uint32_t session_ = 0;
    Message up_, down_;

public:
    MemberTable<slots> members;
    Master<Buffers::wiredRx, Packet, Buffers::wiredMasterTx, slots> wired;
    typename RadioLinks<F, Buffers>::Remote radio;
    AgentSlot<F> slot;

    void init(uint64_t uid, uint8_t wiredSlots = 1, bool localEndpoint = false) {
        wired.init(wiredSlots, &members, slots - 1 - localEndpoint);
        if (localEndpoint) members.peers[slots - 1] = {uid, ++members.revision};
        radio.init(uid);
    }

    template <typename Endpoint = void>
    void service(Endpoint* endpoint = nullptr) {
        if (session_ != radio.session) {
            session_ = radio.session;
            local_ = {};
            up_ = down_ = {};
        }
        if (!valid(radio.nodeId)) {
            // Local scheduling continues during an outage. Do not replay
            // stale events into a subsequent controller session.
            if (wired.peekRxPacket()) wired.popRxData();
            return;
        }

        for (NodeId i = 1; i < slots; ++i) {
            auto& entry = local_[i];
            auto peer = members.peers[i];
            if (entry.observed != peer.generation) {
                entry.observed = peer.generation;
                entry.binding.change();
                if (up_.route == i) up_ = {};
                if (down_.route == i) down_ = {};
            }
            entry.binding.publish(radio, i, peer.uid);
        }

        if (!down_.complete()) {
            if (auto* p = radio.peekRxPacket()) {
                const auto id = p->master.wirelessDstNodeId;
                if (id == control && dataSize(p) == Change::length) {
                    auto c = Change::read(p->master.data);
                    if (localId(c.id)) local_[c.id].binding.accept(c, members.peers[c.id].uid);
                } else if (localId(id) && local_[id].binding.ready) {
                    down_.append(id, p->master.data, dataSize(p));
                }
                radio.popRxData();
            }
        }
        bool local = false;
        if constexpr (!std::is_void_v<Endpoint>) {
            local = endpoint && down_.route == Endpoint::route;
            if (local && down_.complete() && endpoint->consume(down_)) down_ = {};
            if (endpoint && !up_.size) endpoint->produce(up_);
        }
        if (!local && down_.complete() && sendMessage(wired, down_.route, 0, down_)) down_ = {};

        if (!up_.size) {
            if (auto* p = wired.peekRxPacket()) {
                const auto id = p->node.srcNodeId;
                if (localId(id) && members.peers[id].uid) {
                    up_.route = id;
                    up_.size = dataSize(p);
                    std::memcpy(up_.bytes, p->node.data, up_.size);
                }
                wired.popRxData();
            }
        }
        if (up_.size && local_[up_.route].binding.ready &&
            up_.template sendFragment<F>(radio, 0)) up_ = {};
    }
};

template <unsigned MaxAgents = 4, typename F = RadioFrame, unsigned Depth = 2,
          typename Buffers = DefaultBuffers>
class Controller {
    static_assert(!compactRadio<F> || (MaxAgents <= 2 && Buffers::routes < compact::controlRoute));
    static_assert(MaxAgents > 0 && MaxAgents < kMaxNodes && Depth > 0);
    struct Peer {
        NodeId id = 0;
        uint32_t generation = 0;
        RingBuffer<Message, Depth + 1> down;
        Message up;
    };
    struct Route {
        uint64_t uid = 0;
        Export binding;
        NodeId agent = 0, local = 0;
    };
    std::array<Peer, MaxAgents> peers_{};
    std::array<Route, Buffers::routes + 1> routes_{};
    uint32_t session_ = 0;
    unsigned first_ = 0;

    Peer* find(NodeId id) {
        for (auto& p : peers_) if (p.id == id) return &p;
        return nullptr;
    }
    NodeId lookup(NodeId agent, NodeId local) const {
        for (NodeId i = 1; i < routes_.size(); ++i)
            if (routes_[i].agent == agent && routes_[i].local == local) return i;
        return 0;
    }
    void withdraw(Route& r) {
        r.agent = r.local = 0;
        r.uid = 0;
        r.binding.change();
    }
    void reconcile() {
        if (session_ != wired.session) {
            session_ = wired.session;
            for (auto& p : peers_) {
                p.down.clear();
                p.up = {};
            }
            for (auto& r : routes_) if (r.uid) r.binding.change();
        }
        for (auto& p : peers_) {
            if (p.id && members.peers[p.id].generation != p.generation) {
                for (auto& r : routes_) if (r.agent == p.id) {
                    withdraw(r);
                }
                p = {};
            }
        }
        for (NodeId i = 1; i <= MaxAgents; ++i) {
            if (members.peers[i].uid && !find(i)) {
                if (auto* p = find(0)) {
                    p->id = i;
                    p->generation = members.peers[i].generation;
                }
            }
        }
    }
    bool update(Peer& peer, Change c) {
        if (!valid(c.id)) return true;
        auto slot = lookup(peer.id, c.id);
        if (!slot && c.uid) slot = lookup(0, 0);
        if (!slot) return true;
        if (c.uid && !c.send(radio, peer.id)) return false;
        // Invalidate unsent work before reusing a local address. Already
        // transmitted fragments precede the binding echo at the agent.
        peer.down.forEachLive([&](Message& m) { if (m.route == c.id) m.size = 0; });
        if (peer.up.route == c.id) peer.up = {};
        auto& r = routes_[slot];
        withdraw(r);
        if (c.uid) {
            r.agent = peer.id;
            r.local = c.id;
            r.uid = c.uid;
        }
        return true;
    }
    bool receiveRadio(const F& p) {
        auto* peer = find(p.node.srcNodeId);
        if (!peer) return true;
        auto id = p.node.srcWirelessNodeId;
        if (id == control && dataSize(&p) == Change::length) {
            if (peer->up.complete()) return false;
            return update(*peer, Change::read(p.node.data));
        }
        if (!valid(wired.nodeId) || !lookup(peer->id, id)) return true;
        if (peer->up.complete()) return false;
        peer->up.append(id, p.node.data, dataSize(&p));
        return true;
    }
    bool receiveWired(const Packet& p) {
        const auto id = p.master.wirelessDstNodeId;
        if (id == control && dataSize(&p) == Change::length) {
            auto c = Change::read(p.master.data);
            if (valid(c.id) && c.id < routes_.size()) routes_[c.id].binding.accept(c, routes_[c.id].uid);
        } else if (valid(id) && id < routes_.size() && routes_[id].binding.ready) {
            auto& r = routes_[id];
            auto* peer = find(r.agent);
            if (!peer) return true;
            if (peer->down.full()) return false;
            Message m;
            m.route = r.local;
            m.size = dataSize(&p);
            std::memcpy(m.bytes, p.master.data, m.size);
            peer->down.push(m);
        }
        return true;
    }

public:
    MemberTable<MaxAgents + 1> members;
    Node<Buffers::wiredRx, Buffers::wiredNodeTx> wired;
    typename RadioLinks<F, Buffers>::template Host<MaxAgents> radio;
    ControllerSlot<F> slot;

    void init(uint64_t uid) {
        static_assert(F::slots >= 2);
        wired.advertisesController = true;
        wired.init(uid);
        radio.init(F::slots, &members, MaxAgents);
    }
    bool beginRadio(Payload& out, uint32_t duration = F::slotUs) {
        return slot.begin(radio, out, duration);
    }
    // Only foreground-owned state. The wired PS interrupt cannot touch
    // these queues. Keep preparing fragments between wired service windows
    // so even a short ACK turn can replenish the radio transmit window.
    void stageDownlink() {
        for (unsigned i = 0; i < MaxAgents; ++i) {
            auto& peer = peers_[(first_ + i) % MaxAgents];
            if (!peer.id || members.peers[peer.id].generation != peer.generation) continue;
            if (auto* m = peer.down.front()) {
                // A single agent can use spare entries to stage the start
                // of the next window. TxEngine still limits packets in flight.
                const auto limit = compactRadio<F> && radio.numActiveNodes() == 1
                    ? Buffers::radioMasterTx : F::window;
                if (!m->size || (radio.txBufferedFor(peer.id) < limit &&
                                 m->template sendFragment<F>(radio, peer.id)))
                    peer.down.pop();
            }
        }
    }
    void service() {
        reconcile();
        if (auto* p = radio.peekRxPacket()) {
            if (receiveRadio(*p)) radio.popRxData();
            else radio.deferRxData();
        }
        if (valid(wired.nodeId)) {
            for (NodeId i = 1; i < routes_.size(); ++i) {
                auto& r = routes_[i];
                r.binding.publish(wired, i, r.uid);
            }
            if (auto* p = wired.peekRxPacket()) {
                if (receiveWired(*p)) wired.popRxData();
                else wired.deferRxData();
            }
        }
        first_ = (first_ + 1) % MaxAgents;
        stageDownlink();
        for (unsigned i = 0; i < MaxAgents; ++i) {
            auto& peer = peers_[(first_ + i) % MaxAgents];
            if (!peer.id) continue;
            if (peer.up.complete()) {
                auto id = lookup(peer.id, peer.up.route);
                if (id && routes_[id].binding.ready &&
                    sendMessage(wired, 0, id, peer.up)) peer.up = {};
            }
        }
    }
};

// Application-facing node IDs are independent of physical slot owners.
// Exactly one configured controller UID is trusted to announce remote nodes.
template <int RxEntries = 12, int TxEntries = 20>
class Network {
    struct Route {
        uint64_t uid = 0;
        NodeId physical = 0, remote = 0;
        uint32_t generation = 0;
    };
    std::array<Route, kMaxNodes> routes_{};
    uint64_t controllerUid_ = 0;
    NodeId controller_ = 0;
    uint32_t revision_ = 0;
    uint16_t managementCredits_ = 0;
    uint32_t nowMs_ = 0, lastSweep_ = 0;
    std::array<uint8_t, kMaxNodes> epochs_{};
    // Sleeping routes reserve only the logical ID. Their physical address
    // may immediately be reused. generation then holds a wake deadline.
    static bool asleep(const Route& r) { return r.remote == control; }
    NodeId lookup(NodeId physical, NodeId remote) const {
        for (NodeId i = 1; i < kMaxNodes; ++i)
            if (routes_[i].physical == physical && routes_[i].remote == remote) return i;
        return 0;
    }
    void refresh() {
        if (revision_ == members.revision) return;
        revision_ = members.revision;
        controller_ = 0;
        for (auto& r : routes_) {
            if (r.uid && !asleep(r) && members.peers[r.physical].generation != r.generation) r = {};
        }
        for (NodeId id = 1; id < kMaxNodes; ++id) {
            auto p = members.peers[id];
            if (!p.uid) continue;
            if (controllerUid_ ? p.uid == controllerUid_ : id == members.controller) {
                controller_ = id;
            } else if (!lookup(id, 0)) {
                auto slot = routes_[id].uid ? lookup(0, 0) : id;
                if (slot) {
                    routes_[slot] = {p.uid, id, 0, p.generation};
                    ++epochs_[slot];
                }
            }
        }
    }
public:
    Membership members;
    Master<RxEntries, Packet, TxEntries> wired;

    void init(uint64_t controllerUid, uint8_t wiredSlots = 1) {
        controllerUid_ = controllerUid;
        wired.init(wiredSlots, &members);
    }
    void updateTimeMs(uint32_t now) {
        nowMs_ = now;
        if (now - lastSweep_ < 1000) return;
        lastSweep_ = now;
        for (auto& r : routes_)
            if (asleep(r) && int32_t(now - r.generation) >= 0) r = {};
    }
    void sleeping(uint8_t* mask) {
        std::memset(mask, 0, kMaxNodes / 8);
        for (NodeId i = 1; i < kMaxNodes; ++i)
            if (asleep(routes_[i])) mask[i / 8] |= 0x80 >> (i % 8);
    }
    void topology(uint8_t* data) {
        sleeping(data);
        std::memcpy(data + kMaxNodes / 8, epochs_.data(), epochs_.size());
    }

    NodeId find(uint64_t uid) {
        refresh();
        if (uid) for (NodeId i = 1; i < kMaxNodes; ++i)
            if (routes_[i].uid == uid && !asleep(routes_[i])) return i;
        return 0;
    }
    uint64_t uniqueId(NodeId id) {
        refresh();
        return valid(id) && !asleep(routes_[id]) ? routes_[id].uid : 0;
    }
    bool send(NodeId id, const uint8_t* data, uint16_t size) {
        if (!uniqueId(id) || !data || !size || size > kMaxDataSize) return false;
        auto* out = wired.allocateTxPacket();
        if (!out) return false;
        std::memcpy(out, data, size);
        auto r = routes_[id];
        wired.submitTxPacket(r.physical, size, r.remote);
        return true;
    }

    // FieldProtocol uses the split reserve/submit and peek/pop interfaces.
    void submitTxPacket(NodeId id, uint16_t size) {
        refresh();
        const auto r = valid(id) ? routes_[id] : Route{};
        wired.submitTxPacket(r.uid && !asleep(r) ? r.physical : kInvalidNode, size, r.remote);
    }
    void connected(uint8_t* mask) {
        refresh();
        std::memset(mask, 0, kMaxNodes / 8);
        mask[0] = 0x80;
        for (NodeId i = 1; i < kMaxNodes; ++i)
            if (routes_[i].uid && !asleep(routes_[i])) mask[i / 8] |= 0x80 >> (i % 8);
    }
    uint8_t applicationCredits(uint8_t freed) {
        const auto internal = std::min<uint16_t>(managementCredits_, freed);
        managementCredits_ -= internal;
        return freed - internal;
    }

    // Drain in order, including binding changes. Returning false from the
    // application callback leaves that message queued for a later iteration.
    uint8_t* peek(uint16_t& size, NodeId& source) {
        refresh();
        while (auto* p = wired.peekRxPacket()) {
            const auto src = p->node.srcNodeId;
            const auto remote = src == controller_ ? p->node.srcWirelessNodeId : 0;
            if (remote == control && dataSize(p) == Change::length) {
                auto c = Change::read(p->node.data);
                if (valid(c.id)) {
                    auto slot = lookup(src, c.id);
                    const auto previous = slot;
                    if (c.uid) {
                        for (NodeId i = 1; i < kMaxNodes; ++i)
                            if (asleep(routes_[i]) && routes_[i].uid == c.uid) slot = i;
                        if (!slot) slot = lookup(0, 0);
                    }
                    if (slot) {
                        if (c.uid && !c.send(wired, src)) {
                            wired.deferRxData();
                            break;
                        }
                        auto& r = routes_[slot];
                        if (c.uid) {
                            ++managementCredits_;
                            if (previous && previous != slot) routes_[previous] = {};
                            ++epochs_[slot];
                            r = {c.uid, src, c.id, members.peers[src].generation};
                        } else if (c.generation & Change::sleeping) {
                            // Allow oscillator error, discovery and contention on wake.
                            const uint32_t seconds = c.generation & 0xffff;
                            r = {r.uid, 0, control, nowMs_ + seconds * 1200u + 5000u};
                        } else r = {};
                    }
                }
            } else if (auto id = lookup(src, remote)) {
                size = dataSize(p);
                source = id;
                return p->node.data;
            }
            wired.popRxData();
        }
        return nullptr;
    }
    template <typename Receive>
    void service(Receive receive) {
        uint16_t size;
        NodeId id;
        while (auto* data = peek(size, id)) {
            if (!receive(id, data, size)) {
                wired.deferRxData();
                return;
            }
            wired.popRxData();
        }
    }
};

} // namespace microbus::wireless
