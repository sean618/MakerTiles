/*
 * Copyright © 2024 - 2024 Sean Bremner. All rights reserved.>>
 */

#pragma once

#include <cstdint>

#include "../src/fpCommon.hpp"

#ifndef USE_MOCK_MICROBUS

#include "../../microbus/src/microbus.hpp"
#include "../../microbus/src/node.hpp"

#include "testCommon.hpp"

// Match the four RX and four TX entries on the small STM32G0 boards.
using SimNode = microbus::Node<4, 4>;
class MicrobusMasterInterface : public fp::FpInterface {
public:
    uint8_t* allocateTxPacket() override;
    void submitTxPacket(uint8_t dstNodeId, uint16_t packetSize) override;
    uint8_t* peekRxPacket(uint16_t& numBytes, uint8_t& srcNodeId) override;
    bool popRxPacket() override;
};

class MicrobusNodeInterface : public fp::FpInterface {
public:
    uint8_t* allocateTxPacket() override;
    void submitTxPacket(uint8_t dstNodeId, uint16_t packetSize) override;
    uint8_t* peekRxPacket(uint16_t& numBytes, uint8_t& srcNodeId) override;
    bool popRxPacket() override;
    uint8_t getNodeId() const override;

    SimNode* node = nullptr;
};

extern MicrobusMasterInterface microbusMasterNodeItf;
extern MicrobusNodeInterface microbusNodeItf[fp::kMaxNumNodes];

// Faults apply to data frames only. A CRC failure is reported on the
// following beginSlot, just like the DMA pipeline on the boards.
struct LinkFaults {
    unsigned drop = 0;
    unsigned corrupt = 0;
    bool crcError = false;
};

void microbusInitNetwork(const bool nodeActive[], uint8_t scheduledSlots);
uint32_t microbusGetMaxTxCredits();
void microbusTransferAllTxToRx(const bool ignoreNode[], uint8_t* numTxPacketsFreed,
                               LinkFaults& downlink, LinkFaults& uplink);
void microbusGetConnectedNodesBitField(uint8_t connectedNodesBitfield[microbus::kMaxNodes / 8]);

#endif
