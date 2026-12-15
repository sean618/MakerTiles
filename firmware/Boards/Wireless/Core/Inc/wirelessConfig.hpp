#pragma once

#include "microbus/src/compact_radio.hpp"

namespace microbus::wireless {
// Shared by the G030 firmware and the full-system simulation. Only the
// active role occupies RAM. Each agent consumes one of the 16 routes.
struct WirelessBuffers {
    using Radio = CompactRadioFrame<1500, 6>;
    static constexpr uint32_t guardUs = 150;
    static constexpr uint32_t burstPackets = Radio::window;
    // Include the foreground, SPI load, oscillator settling and airtime
    // of the first packet. Bound the rest by the nRF FIFO depth.
    static constexpr uint32_t firstPacketUs = 600;
    static constexpr uint32_t packetUs = 170;
    static constexpr uint32_t fifoDrainUs = 3 * packetUs + 180;
    static_assert(fifoDrainUs >= firstPacketUs);
    // Allow for the wired PS interrupt and polling through the RX command.
    static constexpr uint32_t runningDrainUs = 3 * packetUs + 65;
    static constexpr uint32_t ackSlotUs = 750;
    static constexpr uint32_t ackBudgetUs = 500;
    static_assert(ackBudgetUs + guardUs < ackSlotUs && ackSlotUs <= Radio::slotUs);

    // Approximate controller load to RX_DR at 2 Mbit/s, before SPI readout.
    static constexpr uint32_t rxDelayUs = 395;
    // Nominal fit only. Each refill also checks the live deadline.
    static_assert(rxDelayUs + (burstPackets - 1) * packetUs + guardUs <= Radio::slotUs);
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
