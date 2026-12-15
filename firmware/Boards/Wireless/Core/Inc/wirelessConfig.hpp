#pragma once

#include "microbus/src/compact_radio.hpp"

namespace microbus::wireless {
// Shared by the G030 firmware and the full-system simulation. Only the
// active role occupies RAM. Each agent consumes one of the 16 routes.
struct WirelessBuffers {
    // Set the same pair on every tile in the network.
    static constexpr uint16_t rateKbps = 2000;
    static constexpr uint8_t channel = 42;
    static_assert(rateKbps == 2000 || rateKbps == 1000 || rateKbps == 250);
    static_assert(channel >= 2 && channel <= 80);

    // Fixed 32-byte payload, five-byte address, preamble, control and CRC16.
    // Allow a little over the nominal 329 bits per packet. Keep a burst
    // below 4 ms of continuous TX even at the slowest rate.
    static constexpr uint32_t packetUs = rateKbps == 2000 ? 170 : rateKbps == 1000 ? 335 : 1320;
    static constexpr uint32_t slotUs = rateKbps == 2000 ? 1550 : rateKbps == 1000 ? 2500 : 3400;
    static constexpr uint32_t burstPackets = rateKbps == 250 ? 2 : 6;
    using Radio = CompactRadioFrame<slotUs, burstPackets>;
    static constexpr uint32_t guardUs = 150;
    static constexpr uint32_t firstPacketUs = packetUs + 430;
    static constexpr uint32_t queued = burstPackets < 3 ? burstPackets : 3;
    static constexpr uint32_t fifoDrainUs = queued * packetUs + 180;
    static_assert(fifoDrainUs >= firstPacketUs);
    static constexpr uint32_t runningDrainUs = queued * packetUs + 65;
    static constexpr uint32_t ackSlotUs = rateKbps == 2000 ? 750 : rateKbps == 1000 ? 975 : 2000;
    static constexpr uint32_t ackBudgetUs = packetUs + 330;
    static_assert(ackBudgetUs + guardUs < ackSlotUs && ackSlotUs < slotUs);
    // From controller slot start to RX_DR, before SPI readout.
    static constexpr uint32_t rxDelayUs = 230 + (329000 + rateKbps - 1) / rateKbps;
    static_assert(rxDelayUs + (burstPackets - 1) * packetUs + guardUs <= slotUs);
    static_assert(slotUs < 4000);
    static constexpr uint32_t localSetupUs = 100;
    static_assert(rxDelayUs + localSetupUs < Radio::slotUs);
    static constexpr unsigned agents = 2;
    static constexpr unsigned routes = 16;
    static constexpr unsigned depth = 1;

    static constexpr int wiredRx = 3;
    static constexpr int wiredNodeTx = 4;
    static constexpr int wiredMasterTx = 4;
    static constexpr int radioNodeRx = 4;
    static constexpr int radioNodeTx = Radio::window;
    static constexpr int radioMasterRx = 5;
    static constexpr int radioMasterTx = 8;
};
} // namespace microbus::wireless
