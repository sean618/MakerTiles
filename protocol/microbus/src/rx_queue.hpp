// Copyright (c) 2025 Sean Bremner
// Licensed under the MIT License. See LICENSE file for details.
//
// rx_queue.hpp - inbound packet buffering.
//
// Two parts working together:
//   * a flat pool of PacketEntry slots that incoming DMA writes land in, and
//   * a FIFO of pointers to the slots that turned out to hold application data,
//     waiting to be read out by the application thread.
//
// The split lets the time-critical rx path grab a free slot to receive into
// without touching the application's read queue. When a node leaves, its queued
// packets are invalidated in place (tombstoned) rather than shifted out, so the
// rx path never has to do an O(n) compaction.

#pragma once

#include <array>
#include <cstdint>

#include "microbus/src/diagnostics.hpp"
#include "microbus/src/packet.hpp"
#include "microbus/src/ring_buffer.hpp"

namespace microbus {

template <int MaxPackets, typename Packet = microbus::Packet>
class RxQueue {
    using PacketEntry = FrameEntry<Packet>;
public:
    static_assert(MaxPackets > 2, "RxQueue needs at least 3 slots");

    // A new queue is already empty. On a live link the previous slot may
    // have armed DMA before a timeout was detected. Keep that same target.
    PacketEntry* startReceive(PacketEntry* current) noexcept {
        if (current) {
            reset(current);
            return current;
        }
        pool_[0].inUse = true;
        return &pool_[0];
    }

    // Only ownership changes. DMA and the application can both be using
    // packet bytes during reset. The next receive overwrites a free slot.
    void reset(PacketEntry* receiving = nullptr) noexcept {
        for (auto& entry : pool_) {
            entry.inUse = &entry == receiving || &entry == borrowed_;
        }
        queue_.clear();
        if (borrowed_) queue_.push(borrowed_);
    }

    // Reserve a free pool slot to receive the next packet into. Returns nullptr
    // if the completed-data queue is full (back-pressure on the application).
    PacketEntry* findFreePacket() noexcept {
        if (queue_.full()) {
            return nullptr;
        }
        for (auto& e : pool_) {
            if (!e.inUse) {
                e.inUse = true;
                return &e;
            }
        }
        return nullptr;
    }

    // Hand a received data packet to the application queue (keeps it in use).
    void addDataPacket(PacketEntry* entry) noexcept {
        queue_.push(entry);
    }

    // Invalidate every queued packet from a node that has left (tombstone).
    void removeAllPackets(NodeId nodeId) noexcept {
        queue_.forEachLive([this, nodeId](PacketEntry*& slot) {
            if (slot != nullptr && slot != borrowed_ && slot->packet.node.srcNodeId == nodeId) {
                slot->inUse = false;
                slot = nullptr;
            }
        });
    }

    bool hasData() const { return !queue_.empty(); }

    // ---- application read API ----

    // Peek the next data packet without removing it, skipping any tombstones
    // that have reached the front. Returns nullptr when none are ready.
    Packet* peekNextDataPacket() noexcept {
        for (;;) {
            // A disconnect must not reclaim the front between lookup and pinning.
            [[maybe_unused]] const detail::InterruptGuard guard{};
            if (queue_.empty()) return nullptr;
            PacketEntry* entry = *queue_.front();
            if (entry == nullptr) {
                queue_.pop();  // discard a tombstone and keep looking
            } else {
                borrowed_ = entry;
                return &entry->packet;
            }
        }
    }

    // End a serialized forwarding attempt without consuming the packet.
    // A subsequent disconnect can now reclaim it like any other queued data.
    void defer() noexcept { borrowed_ = nullptr; }

    // Release the front data packet back to the pool. Call only after a
    // successful peek (so the front is known non-null).
    bool popNextDataPacket() noexcept {
        [[maybe_unused]] const detail::InterruptGuard guard{};
        PacketEntry** front = queue_.front();
        MB_ASSERT(front != nullptr && *front != nullptr, "pop with no ready packet");
        if (front == nullptr || *front == nullptr) {
            return false;
        }
        borrowed_ = nullptr;
        (*front)->inUse = false;
        queue_.pop();
        return true;
    }

private:
    std::array<PacketEntry, MaxPackets> pool_{};
    RingBuffer<PacketEntry*, MaxPackets> queue_{};
    PacketEntry* borrowed_ = nullptr;
};

}  // namespace microbus
