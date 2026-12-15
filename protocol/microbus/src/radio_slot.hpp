// Copyright (c) 2026 Sean Bremner
// Licensed under the MIT License. See LICENSE file for details.
#pragma once

#include "microbus/src/microbus.hpp"
#include "microbus/src/compact_radio.hpp"
#include <type_traits>

namespace microbus::wireless {

using RadioFrame = Frame<32, 500, 4>;
using Payload = std::array<uint8_t, 32>;

template<typename F>
inline constexpr bool compactRadio = std::is_same_v<F, CompactRadioFrame<F::slotUs, F::window>>;

// Fixed-length radio payload. The radio supplies CRC outside these 32 bytes.
// Empty frames can point to short DMA stubs, so never read their trailing bytes.
template <typename F>
void encode(Payload& bytes, const F& frame) {
    if constexpr (compactRadio<F>) {
        compact::pack(bytes, frame);
    } else {
        static_assert(sizeof(F) - kCrcBytes == 32);
        bytes.fill(0);
        std::memcpy(bytes.data(), &frame, 32 - F::capacity + dataSize(&frame));
    }
}

template <typename F>
bool decode(F& frame, const Payload* bytes, bool fromMaster) {
    frame = {};
    if (!bytes) return false;
    if constexpr (compactRadio<F>) {
        if (!compact::unpack(frame, *bytes, fromMaster)) return false;
    } else {
        static_assert(sizeof(F) - kCrcBytes == 32);
        std::memcpy(&frame, bytes->data(), 32);
    }
    const auto n = dataSize(&frame);
    if (protocolVersion(&frame) != kProtocolVersion || n > F::capacity) return false;
    switch (packetType(&frame)) {
        case PacketType::MasterReset:
        case PacketType::MasterEmpty: return fromMaster && !n;
        case PacketType::MasterData: return fromMaster && n;
        case PacketType::NewNodeResponse: return fromMaster && n && n % kNewNodeEntrySize == 0;
        case PacketType::NewNodeRequest:
            return !fromMaster && n == kNewNodeEntrySize &&
                   readNewNodeEntry(frame.node.data).uniqueId != 0;
        case PacketType::NodeEmpty:
        case PacketType::NodeData:
            return !fromMaster && frame.node.srcNodeId > 0 && frame.node.srcNodeId < kMaxNodes &&
                   (packetType(&frame) == PacketType::NodeData ? n != 0 : n == 0);
        default: return false;
    }
}

// Start once per timer tick. If false, finish that slot with receive(),
// passing nullptr for silence, a missed frame or a hardware CRC failure.
template <typename F>
struct ControllerSlot {
    // Idle controllers only listen. A contention request opens a normal
    // scheduling interval in which the actual join handshake takes place.
    bool passive = false;
    uint32_t discoveryUs = 0;
    bool listening = false;
    // Only the wireless board enables passive operation. Pause on a master
    // turn so the first frame after silence always carries a fresh schedule.
    // Missing replies after real traffic are ambiguous. Give an agent
    // time to report its backlog before taking the long idle pause.
    bool recentData = false, missedReply = false, unanswered = false;
    uint8_t retries = 0;
    uint16_t quiet = 0, pause = 0;
    // Count only assigned reply turns. Silence during discovery, idle
    // listening or an unclaimed join slot is expected.
    uint32_t replyTurns = 0, missedTurns = 0, extendedPolls = 0;
    // Keep the passive poll interval at or below 500 ms for longer slots.
    static constexpr unsigned quietSlots = 8;
    static constexpr unsigned recoverySlots = 3 * quietSlots;
    static constexpr unsigned pauseSlots = std::min(500u, unsigned(500000 / F::slotUs));
    // Fit four increasingly spaced polls inside one normal pause. The
    // last wait consumes the remainder, keeping the original poll deadline.
    static constexpr unsigned retryCount = 4;
    static constexpr unsigned retryWindows = retryCount * quietSlots;
    static_assert(pauseSlots > retryWindows);
    static constexpr unsigned firstWait = std::max(unsigned(F::slots + 2),
                                                  (pauseSlots - retryWindows) / 24);
    static constexpr unsigned retryCost = firstWait * ((1u << retryCount) - 1) + retryWindows;
    static_assert(pauseSlots > retryCost + F::slots + 1);
    uint16_t span = pauseSlots;
    static_assert(2 * pauseSlots * F::slotUs < nodeTimeout(F::slotUs));
    void activity(bool data = false) {
        quiet = pause = 0;
        recentData = data;
        missedReply = unanswered = false;
        retries = 0;
        span = pauseSlots;
    }
    template <int N, int T, unsigned Slots>
    bool begin(Master<N, F, T, Slots>& master, Payload& bytes, uint32_t duration = F::slotUs) {
        listening = passive && !discoveryUs && !master.numActiveNodes();
        if (listening) {
            activity();
            return false;
        }
        discoveryUs = discoveryUs > duration ? discoveryUs - duration : 0;
        master.updateTimeUs(duration);
        if (passive) {
            // Let the last advertised schedule expire before restarting.
            // Downlink work then interrupts the idle wait immediately.
            const bool pending = master.hasPendingTx();
            if (discoveryUs || (pending && span - pause > F::slots + 1))
                activity(pending);
            if (pause) {
                --pause;
                listening = true;
                return false;
            }
            const auto limit = missedReply ? recoverySlots : quietSlots;
            if (quiet >= limit && master.currentTxNode == kMasterNode) {
                // If the last assigned turn was silent after traffic,
                // poll again soon. Ordinary idle polls never arm retries.
                if (unanswered && (recentData || retries) && retries < retryCount) {
                    span = firstWait << retries++;
                    recentData = missedReply = unanswered = false;
                    quiet = 0;
                } else {
                    const bool finish = retries == retryCount && unanswered;
                    activity();
                    if (finish) span = pauseSlots - retryCost;
                }
                pause = span - 1;
                listening = true;
                return false;
            }
            if (quiet == quietSlots && missedReply) ++extendedPolls;
            ++quiet;
        }
        if (master.currentTxNode != kMasterNode) return false;
        F* tx = nullptr;
        master.halfDuplexTransmit(&tx, compactRadio<F>);
        if (packetType(tx) != PacketType::MasterEmpty) activity(packetType(tx) == PacketType::MasterData);
        encode(bytes, *tx);
        return true;
    }
    template <int N, int T, unsigned Slots>
    bool receive(Master<N, F, T, Slots>& master, const Payload* bytes) {
        auto* p = master.rxBuffer();
        if (listening) {
            if (decode(*p, bytes, false) && packetType(p) == PacketType::NewNodeRequest)
                discoveryUs = 500000;
            return false;
        }
        const bool ok = decode(*p, bytes, false) &&
            (packetType(p) == PacketType::NewNodeRequest
                ? master.currentTxNode == kUnallocatedNode
                : master.currentTxNode == p->node.srcNodeId);
        // An ACK can carry a nonzero backlog while the sender waits for
        // its retransmit window. Keep scheduling until that work drains.
        if (ok && (packetType(p) != PacketType::NodeEmpty || p->node.bufferLevel != 0))
            activity(packetType(p) != PacketType::NewNodeRequest);
        if (master.currentTxNode != kUnallocatedNode && master.currentTxNode != kMasterNode) {
            unanswered = !ok;
            ++replyTurns;
            if (!ok) {
                ++missedTurns;
                if (recentData) missedReply = true;
            }
        }
        master.halfDuplexReceive(!ok, compactRadio<F>);
        return ok;
    }
};

template <typename F>
class AgentSlot {
    uint32_t next_ = 0;
    uint8_t remaining_ = 0;
    uint64_t uid_ = 0;
    uint32_t quietUs_ = 0, delayUs_ = 0, random_ = 0;
    uint8_t exponent_ = 0;
    void backoff() {
        random_ = random_ * 1664525u + 1013904223u;
        delayUs_ = (100000u + (random_ >> 16)) << exponent_;
        if (exponent_ < 4) ++exponent_;
        quietUs_ = 0;
    }
public:
    void enableDiscovery(uint64_t uid) {
        uid_ = uid;
        random_ = uint32_t(uid) ^ uint32_t(uid >> 32);
        backoff();
    }

    // Synchronise using the timestamp of the controller's slot boundary
    // (hardware RX timestamp minus the calibrated on-air/IRQ delay).
    uint32_t nextBoundaryUs() const { return next_; }

    template <int N, int T>
    bool begin(Node<N, T, F>& node, Payload& bytes, uint32_t nowUs,
               uint32_t duration = F::slotUs, bool granted = true) {
        node.updateTimeUs(duration);
        const int32_t late = static_cast<int32_t>(nowUs - next_);
        if (late > static_cast<int32_t>(F::slotUs / 10) ||
            late < -static_cast<int32_t>(F::slotUs / 10)) remaining_ = 0;
        next_ = nowUs + duration;
        const bool scheduled = node.isTxSlot();
        if (uid_ && node.nodeId == kUnallocatedNode) {
            quietUs_ += duration;
            if (!remaining_ && quietUs_ >= delayUs_) {
                F request{};
                makeNewNodeRequest(&request, uid_);
                encode(bytes, request);
                backoff();
                return true;
            }
        }
        if (!remaining_) return false;
        --remaining_;
        if (!scheduled || !granted) return false;
        F* tx = nullptr;
        node.halfDuplexTransmit(&tx, duration < F::slotUs);
        if (!tx) return false;
        encode(bytes, *tx);
        return true;
    }

    template <int N, int T>
    bool receive(Node<N, T, F>& node, const Payload* bytes, uint32_t boundaryUs) {
        auto* p = node.rxBuffer();
        const bool ok = decode(*p, bytes, true);
        if (ok) {
            quietUs_ = 0;
            exponent_ = 0;
            next_ = boundaryUs + F::slotUs;
            // The first slot after reception was decided by an older
            // schedule. After loss of sync, listen through that slot.
            if (!remaining_ || packetType(p) == PacketType::MasterReset)
                node.invalidateCurrentSlot();
            remaining_ = F::slots + 1;
        }
        node.halfDuplexReceive(!ok);
        return ok;
    }
};

} // namespace microbus::wireless
