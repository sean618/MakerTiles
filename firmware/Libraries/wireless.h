#pragma once

#ifndef TEST_WIRELESS
#include "project.h"
#endif

#if defined(ENABLE_WIRELESS_MODULE) || defined(TEST_WIRELESS)
#include "fieldprotocol/src/fpProcessor.hpp"
#include "wireless/board.hpp"
#include "wirelessConfig.hpp"

namespace microbus::wireless {
// A real FieldProtocol endpoint on a reserved local route. The existing
// bridge carries it exactly like a tile, including normal fragmentation.
struct WirelessFields {
    using Table = fp::FieldTable;
    static constexpr NodeId route = WirelessBuffers::routes;
    fp::FpProcessor processor{};
    const fp::FieldTable* table{};
    void init(uint64_t uid, const fp::FieldTable* diagnostics);
    bool consume(Message& msg);
    void produce(Message& msg);
};

using Board = WirelessBoard<WirelessBuffers, WirelessFields>;
using BoardFrame = Board::FrameType;
} // namespace microbus::wireless
#endif

#if defined(ENABLE_WIRELESS_MODULE) && !defined(WIRELESS_ESP)
#include "nrf24.h"
struct WirelessBusConfig;

void initWireless(const WirelessBusConfig& bus, const Nrf24Config& radio,
                  uint64_t uid, const fp::FieldTable* diagnostics);
void loopWireless();
void wirelessPacketStart(uint16_t pin);
#endif
