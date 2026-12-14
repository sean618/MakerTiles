/*
 * Copyright © 2024 - 2024 Sean Bremner. All rights reserved.>>
 */

// ============================================================== //
// Real microbus network configuration. Compiled only when linking against the
// external microbus library (i.e. not in the mock test build).
// ============================================================== //

#include "../src/fpCommon.hpp"

#ifndef USE_MOCK_MICROBUS

#include <cassert>
#include <cstdint>
#include <cstring>

#include "../src/fpDaemon.hpp"
#include "../src/fpMaster.hpp"
#include "../src/fpNode.hpp"
#include "realMicrobus.hpp"

#include "../../microbus/src/master.hpp"
#include "../../microbus/src/microbus.hpp"
#include "../../microbus/src/node.hpp"

using namespace fp;
using namespace microbus;

namespace microbus {
// Diagnostics globals declared in diagnostics.hpp; the embedding application
// owns them, and for the system test this adapter is that host.
std::FILE* logSink = nullptr;
bool loggingEnabled = false;
uint64_t cycleIndex = 0;
}  // namespace microbus

namespace {

constexpr uint8_t kMaxMasterNodeTxBufferSize = 5;
constexpr uint8_t kMaxMasterNodeRxBufferSize = 5;

microbus::Master<kMaxMasterNodeRxBufferSize> microbusMaster;
SimNode microbusNode[kMaxNodes];
bool activeNodes[kMaxNodes];

}  // namespace

MicrobusMasterInterface microbusMasterNodeItf;
MicrobusNodeInterface microbusNodeItf[kMaxNodes];

// ---- Master interface ---- //
uint8_t* MicrobusMasterInterface::allocateTxPacket() {
    return microbusMaster.allocateTxPacket();
}
void MicrobusMasterInterface::submitTxPacket(uint8_t dstNodeId, uint16_t numBytes) {
    microbusMaster.submitTxPacket(dstNodeId, numBytes);
}
uint8_t* MicrobusMasterInterface::peekRxPacket(uint16_t& numBytes, uint8_t& srcNodeId) {
    return microbusMaster.peekRxData(&numBytes, &srcNodeId);
}
bool MicrobusMasterInterface::popRxPacket() {
    return microbusMaster.popRxData();
}

// ---- Node interface ---- //
uint8_t* MicrobusNodeInterface::allocateTxPacket() {
    return node->allocateTxPacket();
}
void MicrobusNodeInterface::submitTxPacket(uint8_t dstNodeId, uint16_t numBytes) {
    node->submitTxPacket(dstNodeId, numBytes);
}
uint8_t* MicrobusNodeInterface::peekRxPacket(uint16_t& numBytes, uint8_t& srcNodeId) {
    return node->peekRxData(&numBytes, &srcNodeId);
}
bool MicrobusNodeInterface::popRxPacket() {
    return node->popRxData();
}
uint8_t MicrobusNodeInterface::getNodeId() const {
    return node->nodeId;
}

uint32_t microbusGetMaxTxCredits() {
    return kMaxMasterNodeTxBufferSize;
}

void microbusInitNetwork(const bool nodeActive[], uint8_t numTxNodesScheduled) {
    microbusMaster = {};
    microbusMaster.init(numTxNodesScheduled);

    activeNodes[0] = false;
    for (uint8_t n = 1; n < kMaxNumNodes; n++) {
        activeNodes[n] = nodeActive[n];
        if (nodeActive[n]) {
            uint64_t uniqueId = fpTestRand();
            uniqueId = (uniqueId << 32) | fpTestRand();
            microbusNode[n].init(uniqueId);
            microbusNodeItf[n].node = &microbusNode[n];
            microbusNodeItf[n].isDaemon = false;
            microbusNodeItf[n].daemonMasterLink = false;
        }
    }
}

// ===================================== //

namespace {
// Empty slots only have a PacketStub. Avoid reading past it in the simulator.
// Poison all bytes outside the transfer so oversized reads cannot pass by luck.
Packet transfer(const Packet* source, LinkFaults& faults) {
    faults.crcError = false;
    if (!source) return {};
    const auto type = packetType(source);
    const bool data = type == PacketType::MasterData || type == PacketType::NodeData;
    if (data && faults.drop) {
        --faults.drop;
        return {};
    }
    Packet wire{};
    const bool empty = type == PacketType::MasterEmpty || type == PacketType::NodeEmpty;
    std::memset(&wire, 0xa5, sizeof(wire));
    std::memcpy(&wire, source, empty ? kHeaderSize : kDmaBytes);
    if (data && faults.corrupt) {
        --faults.corrupt;
        faults.crcError = true;
        reinterpret_cast<uint8_t*>(&wire)[kHeaderSize] ^= 1;
    }
    return wire;
}
}  // namespace

void microbusTransferAllTxToRx(const bool ignoreNode[], uint8_t* numTxPacketsFreed,
                               LinkFaults& downlink, LinkFaults& uplink) {
    ++microbus::cycleIndex;
    microbusMaster.updateTimeUs(kSlotTimeUs);
    Packet* masterRx;
    Packet* masterTx;
    microbusMaster.fullDuplexBeginSlot(&masterTx, &masterRx, uplink.crcError);
    const bool previousCrcError = downlink.crcError;
    const Packet broadcast = transfer(masterTx, downlink);
    *numTxPacketsFreed = microbusMaster.fullDuplexEndSlot();

    const Packet* reply = nullptr;
    bool collision = false;
    for (uint8_t n = 1; n < kMaxNumNodes; ++n) {
        if (!activeNodes[n]) continue;
        Packet* tx = nullptr;
        Packet* rx;
        microbusNode[n].updateTimeUs(kSlotTimeUs);
        microbusNode[n].fullDuplexBeginSlot(&tx, &rx, previousCrcError);
        if (tx && !ignoreNode[n]) {
            if (reply) collision = true;
            reply = tx;
        }
        microbusNode[n].fullDuplexEndSlot();
        *rx = ignoreNode[n] ? Packet{} : broadcast;
    }
    *masterRx = transfer(collision ? nullptr : reply, uplink);
}

void microbusGetConnectedNodesBitField(uint8_t connectedNodesBitfield[kMaxNodes / 8]) {
    microbusMaster.getConnectedNodes(connectedNodesBitfield);
}

#endif
