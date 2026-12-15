#pragma once

#include "fpCommon.hpp"
#include <atomic>

namespace fp {

// Single producer (USB OUT) and single consumer (protocol timer). A frame
// may cross any number of transfers, including a split in the length prefix.
// The producer owns the tail until the complete frame has been published.
template<uint16_t Slots>
class DaemonRxQueue {
    static_assert(Slots > 1);
    static_assert(std::atomic<uint16_t>::is_always_lock_free);
    uint8_t frames_[Slots][kMaxDaemonPacketSize]{};
    std::atomic<uint16_t> head_{0}, tail_{0};
    uint16_t used_ = 0;

    static uint16_t length(const uint8_t* p) {
        return p[0] | (uint16_t(p[1]) << 8);
    }

public:
    uint32_t highWater = 0;
    uint32_t completed = 0;
    uint32_t malformed = 0;

    // The caller retains the unconsumed suffix until space becomes available.
    uint16_t push(const uint8_t* data, uint16_t size) {
        uint16_t pos = 0;
        while (pos < size) {
            const auto tail = tail_.load(std::memory_order_relaxed);
            const auto head = head_.load(std::memory_order_acquire);
            if (circularBufferFull(head, tail, Slots)) break;
            auto* frame = frames_[tail];
            while (used_ < 2 && pos < size) frame[used_++] = data[pos++];
            if (used_ < 2) break;
            const auto total = length(frame);
            if (total < kFpDaemonHeaderBytes || total > kMaxDaemonPacketSize) {
                ++malformed;
                used_ = 0;
                return size; // No sync marker. Discard the rest of this transfer.
            }
            const auto n = std::min<uint16_t>(total - used_, size - pos);
            std::memcpy(frame + used_, data + pos, n);
            used_ += n;
            pos += n;
            if (used_ == total) {
                used_ = 0;
                const auto next = incrAndWrap(tail, 1, Slots);
                highWater = std::max(highWater, circularBufferLength(head, next, Slots));
                ++completed;
                tail_.store(next, std::memory_order_release);
            }
        }
        return pos;
    }

    uint8_t* peek(uint16_t& size) {
        const auto head = head_.load(std::memory_order_relaxed);
        if (head == tail_.load(std::memory_order_acquire)) return nullptr;
        size = length(frames_[head]);
        return frames_[head];
    }

    bool pop() {
        const auto head = head_.load(std::memory_order_relaxed);
        if (head == tail_.load(std::memory_order_acquire)) return false;
        head_.store(incrAndWrap(head, 1, Slots), std::memory_order_release);
        return true;
    }

    uint32_t count() const {
        return circularBufferLength(head_.load(), tail_.load(), Slots);
    }

    // Reset only when both the producer and consumer are excluded.
    void reset() {
        head_.store(0);
        tail_.store(0);
        used_ = 0;
    }
};
} // namespace fp
