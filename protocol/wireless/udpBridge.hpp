#pragma once
#include "microbus/src/wireless.hpp"

namespace microbus::wireless::udp {
// Little-endian C3 peers. Each batch carries up to seven independent
// sequence numbers, so a retransmission can share space with new data.
constexpr unsigned batch = 7;
constexpr uint32_t magic = 0x3146544d;
struct Record {
    uint32_t seq;
    uint8_t route, size, bytes[kMaxDataSize + 2];
};
struct Datagram {
    uint64_t uid;
    uint32_t version, source, target, consumed, received;
    uint8_t count, seed, reserved[2];
    Record records[batch];
    unsigned length() const { return offsetof(Datagram, records) + count * sizeof(Record); }
    bool validLength(unsigned n) const {
        if (n < offsetof(Datagram, records) || version != magic || !source || !uid ||
            count > batch || n != length() || seed > 1 || (!target && count)) return false;
        for (unsigned i = 0; i < count; ++i) {
            const auto& r = records[i];
            if (r.size > sizeof(r.bytes)) return false;
            if (r.route == control) {
                if (r.size != Change::length) return false;
            } else if (!valid(r.route) || r.size <= 2 || r.bytes[0] || r.bytes[1] != r.size-2)
                return false;
        }
        return true;
    }
};
static_assert(sizeof(Datagram) == 1320);

class Window {
    static constexpr unsigned width = 32;
    static constexpr uint32_t retryUs = 12000, flushUs = 1100, idleUs = 100000;
    struct Pending {
        Record record;
        uint32_t sentAt;
        bool sent, acknowledged;
    };
    Pending tx[width];
    Record rx[width];
    uint32_t base, end, head, mask, lastSend;
    bool dirty;
public:
    void reset(uint32_t now) {
        base = end = head = mask = 0;
        lastSend = now;
        dirty = true;
    }
    unsigned buffered() const { return end-base; }
    void push(NodeId route, const uint8_t* bytes, unsigned n) {
        auto& p = tx[end % width];
        p.record = {};
        p.record.seq = end++;
        p.record.route = route;
        p.record.size = n;
        std::memcpy(p.record.bytes, bytes, n);
        p.acknowledged = p.sent = false;
    }
    const Record* front() const { return mask & 1 ? &rx[head % width] : nullptr; }
    void pop() {
        ++head;
        mask >>= 1;
        dirty = true;
    }
    void receive(const Datagram& d) {
        // Cumulative ACK frees capacity only after the bridge consumes
        // data. Selective bits suppress retries while it is backpressured.
        if (d.consumed-base <= buffered()) {
            base = d.consumed;
            for (unsigned i = 0; i < buffered(); ++i)
                if (d.received & (1u << i)) tx[(base+i)%width].acknowledged = true;
        }
        for (unsigned i = 0; i < d.count; ++i) {
            auto& r = d.records[i];
            auto offset = r.seq-head;
            if (offset < width && !(mask & (1u << offset))) {
                rx[r.seq%width] = r;
                mask |= 1u << offset;
            }
            dirty = true;
        }
    }
    bool prepare(Datagram& d, uint32_t now) {
        if (now-lastSend < flushUs) return false;
        d.count = 0;
        for (unsigned i = 0; i < buffered() && d.count < batch; ++i) {
            auto& p = tx[(base+i)%width];
            if (p.acknowledged || (p.sent && now-p.sentAt < retryUs)) continue;
            d.records[d.count++] = p.record;
            p.sent = true;
            p.sentAt = now;
        }
        if (!d.count && !dirty && now-lastSend < idleUs) return false;
        dirty = false;
        lastSend = now;
        d.consumed = head;
        d.received = mask;
        return true;
    }
};

template<class F, unsigned N, bool Host>
class Bridge {
    static_assert(F::capacity == kMaxDataSize+2 && F::window == 32);
    struct Peer {
        Window window;
        uint64_t uid;
        uint32_t address, local, remote, lastRx;
        bool established;
    };
    Peer peers[N]{};
    MemberTable<N+1>* members = nullptr;
    uint64_t uid = 0;
    uint8_t scratch[F::capacity]{};
    F input{};
    unsigned cursor = 0;
    static constexpr unsigned timeoutUs = 1000000;
    void close(unsigned i) {
        auto& p = peers[i];
        if constexpr (Host) {
            if (p.established) members->peers[i+1] = {0, ++members->revision};
        } else {
            nodeId = kInvalidNode;
            ++session;
        }
        p.local = p.remote = p.address = 0;
        p.established = false;
        p.window.reset(0);
    }
public:
    NodeId nodeId = kInvalidNode;
    uint32_t session = 0;
    bool onesSeed = false;
    void init(uint64_t id) { uid = id; }
    void init(unsigned, MemberTable<N+1>* table, unsigned) { members = table; }
    void setUid(uint64_t id) { uid = id; }
    bool started() const { return peers[0].local != 0; }
    void start(uint32_t now, uint32_t address, uint32_t nonce) {
        auto& p = peers[0];
        if (p.local) return;
        p.address = address;
        p.local = nonce;
        p.lastRx = now;
        p.window.reset(now);
    }
    void expire(uint32_t now) {
        for (unsigned i = 0; i < N; ++i)
            if (peers[i].local && now-peers[i].lastRx >= timeoutUs) close(i);
    }
    void receive(const Datagram& d, unsigned bytes, uint32_t address, uint32_t now, uint32_t nonce) {
        if (!address || !d.validLength(bytes) || d.uid == uid) return;
        // A hello reserves a slot. Publish membership only when the agent
        // echoes our fresh challenge. Old sessions cannot reclaim a route.
        if constexpr (Host) {
            if (!d.target) {
                Peer* free = nullptr;
                for (auto& p : peers) {
                    if (!p.local) free = &p;
                    else if (p.address == address || p.uid == d.uid) return;
                }
                if (!free || !nonce) return;
                free->local = nonce;
                free->uid = d.uid;
                free->address = address;
                free->remote = d.source;
                free->lastRx = now;
                free->window.reset(now);
                return;
            }
        }
        for (unsigned i = 0; i < N; ++i) {
            auto& p = peers[i];
            if (!p.local || p.address != address || p.local != d.target) continue;
            if (p.remote && (p.remote != d.source || p.uid != d.uid)) return;
            if (!p.established) {
                p.established = true;
                if constexpr (Host) members->peers[i+1] = {d.uid, ++members->revision};
                else {
                    p.remote = d.source;
                    p.uid = d.uid;
                    nodeId = 1;
                    ++session;
                }
            }
            if constexpr (!Host) onesSeed = d.seed;
            p.lastRx = now;
            p.window.receive(d);
            return;
        }
    }
    uint32_t send(unsigned i, Datagram& d, uint32_t now) {
        auto& p = peers[i];
        if (!p.local || !p.window.prepare(d, now)) return 0;
        d.version = magic;
        d.uid = uid;
        d.source = p.local;
        d.target = p.remote;
        d.seed = onesSeed;
        return p.address;
    }
    int numActiveNodes() const {
        int n = 0;
        for (auto& p : peers) n += p.established;
        return n;
    }
    unsigned txBufferedFor(NodeId id) const { return peers[Host ? id-1 : 0].window.buffered(); }
    friend uint8_t* reserveFor(Bridge& link, NodeId id) {
        auto& peer = link.peers[Host ? id-1 : 0];
        if (!peer.established || peer.window.buffered() >= F::window) return nullptr;
        return link.scratch;
    }
    void submitTxPacket(NodeId id, unsigned n, NodeId route) {
        peers[Host ? id-1 : 0].window.push(route, scratch, n);
    }
    F* peekRxPacket() {
        for (unsigned i = 0; i < N; ++i, deferRxData()) {
            auto& p = peers[cursor];
            if (!p.established) continue;
            auto r = p.window.front();
            if (!r) continue;
            setDataSize(&input, r->size);
            if constexpr (Host) {
                input.node.srcNodeId = cursor+1;
                input.node.srcWirelessNodeId = r->route;
                std::memcpy(input.node.data, r->bytes, r->size);
            } else {
                input.master.wirelessDstNodeId = r->route;
                std::memcpy(input.master.data, r->bytes, r->size);
            }
            return &input;
        }
        return nullptr;
    }
    void deferRxData() { cursor = (cursor+1)%N; }
    void popRxData() { peers[cursor].window.pop(); deferRxData(); }
};
}
