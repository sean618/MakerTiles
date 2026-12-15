// Copyright (c) 2026 Sean Bremner
// Licensed under the MIT License. See LICENSE file for details.
#pragma once

#include <array>
#include "microbus/src/packet.hpp"

namespace microbus::wireless {

// MicroBus still operates on its native four-slot schedule in RAM. Only
// the nRF payload uses this six-byte header. The board supports two agents,
// so each owner takes two bits and repeated owners share one ACK byte.
template<uint32_t SlotUs, uint8_t Window = kSlidingWindowSize>
using CompactRadioFrame = Frame<40, SlotUs, 4, Window>;

namespace compact {
using Bytes = std::array<uint8_t, 32>;
constexpr uint8_t header = 6;
constexpr uint8_t join = 3;
constexpr uint8_t lead = 0x20;
constexpr uint8_t controlRoute = 31;

inline PacketType type(const Bytes& bytes) {
    return static_cast<PacketType>(bytes[0] >> 5);
}

// Only a MasterData lead can shorten the following reply. The two
// otherwise unused address codes 00 and 11 mean agents 1 and 2 with
// a short reply. Normal addresses and all continuations are unchanged.
inline bool shortReply(const Bytes& bytes) {
    const auto code = bytes[2] >> 6;
    return type(bytes) == PacketType::MasterData && (bytes[2] & lead) &&
           (code == 0 || code == 3);
}
inline void grantShortReply(Bytes& bytes) { bytes[2] ^= 0x40; }

template<uint32_t Us, uint8_t Window>
void pack(Bytes& bytes, const CompactRadioFrame<Us, Window>& frame, bool continuation = false) {
    static_assert(CompactRadioFrame<Us, Window>::capacity == Bytes{}.size() - header);
    const auto kind = packetType(&frame);
    const auto size = dataSize(&frame);
    bytes.fill(0);
    if (size > frame.capacity) return;
    const bool uplink = kind == PacketType::NodeData || kind == PacketType::NodeEmpty ||
                        kind == PacketType::NewNodeRequest;
    const bool data = kind == PacketType::MasterData || kind == PacketType::NodeData;
    bytes[0] = (uint8_t(kind) << 5) | size;
    bytes[1] = data ? frame.txSeqNum : kNoSeq;
    // Byte 2 holds the agent ID, lead marker and local route. Never
    // inspect the unused route or data of an empty DMA stub.
    const NodeId route = data ? (uplink ? frame.node.srcWirelessNodeId : frame.master.wirelessDstNodeId) : 0;
    bytes[2] = (continuation ? 0 : lead) | (route == kInvalidNode ? controlRoute : route);
    if (uplink) {
        if (kind != PacketType::NewNodeRequest) {
            bytes[2] |= frame.node.srcNodeId << 6;
            bytes[3] = frame.node.ackSeqNum;
            bytes[4] = frame.node.bufferLevel;
        }
        if (size) std::memcpy(bytes.data() + header, frame.node.data, size);
    } else {
        if (data) bytes[2] |= frame.master.dstNodeId << 6;
        bytes[4] = bytes[5] = kNoSeq;
        for (unsigned i = 0; !continuation && i < frame.slots; ++i) {
            const auto id = frame.master.nextTxNodeId[i];
            bytes[3] |= (id == kUnallocatedNode ? join : id) << (2 * i);
            if (id == 1 || id == 2) bytes[3 + id] = frame.master.nextTxNodeAckSeqNum[i];
        }
        if (size) std::memcpy(bytes.data() + header, frame.master.data, size);
    }
}

template<uint32_t Us, uint8_t Window>
bool unpack(CompactRadioFrame<Us, Window>& frame, const Bytes& bytes, bool fromMaster, bool continuation = false) {
    const auto kind = type(bytes);
    const auto size = bytes[0] & 31u;
    const NodeId id = (bytes[2] >> 6) ^ unsigned(shortReply(bytes));
    const NodeId route = bytes[2] & 31;
    const bool uplink = kind == PacketType::NodeData || kind == PacketType::NodeEmpty ||
                        kind == PacketType::NewNodeRequest;
    if (continuation && (kind != (fromMaster ? PacketType::MasterData : PacketType::NodeData) ||
                         !size)) return false;
    if (bool(bytes[2] & lead) == continuation || size > frame.capacity || kind == PacketType::Null ||
        uplink == fromMaster) return false;
    const bool addressed = kind == PacketType::MasterData || kind == PacketType::NodeData ||
                           kind == PacketType::NodeEmpty;
    if (addressed ? (id != 1 && id != 2) : id != 0) return false;
    setVersionAndType(&frame, kind);
    setDataSize(&frame, size);
    frame.txSeqNum = bytes[1];
    const auto local = route == controlRoute ? kInvalidNode : route;
    if (uplink) {
        frame.node.srcNodeId = id ? id : kUnallocatedNode;
        frame.node.srcWirelessNodeId = local;
        frame.node.ackSeqNum = bytes[3];
        frame.node.bufferLevel = bytes[4];
        std::memcpy(frame.node.data, bytes.data() + header, size);
    } else {
        frame.master.dstNodeId = kind == PacketType::NewNodeResponse ? kUnallocatedNode :
                                 id ? id : kInvalidNode;
        frame.master.wirelessDstNodeId = local;
        for (unsigned i = 0; i < frame.slots; ++i) {
            const auto owner = (bytes[3] >> (2 * i)) & 3;
            frame.master.nextTxNodeId[i] = owner == join ? kUnallocatedNode : owner;
            frame.master.nextTxNodeAckSeqNum[i] = owner == 1 || owner == 2 ? bytes[3 + owner] : kNoSeq;
        }
        std::memcpy(frame.master.data, bytes.data() + header, size);
        if (kind == PacketType::NewNodeResponse) {
            for (unsigned i = 0; i + kNewNodeEntrySize <= size; i += kNewNodeEntrySize) {
                const auto assigned = readNewNodeEntry(frame.master.data + i).nodeId;
                if (assigned != 1 && assigned != 2) return false;
            }
        }
    }
    return true;
}
} // namespace compact
} // namespace microbus::wireless
