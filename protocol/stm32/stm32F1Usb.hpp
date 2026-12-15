#pragma once

#include "project.h"
#include "FieldProtocol/daemonRxQueue.hpp"

// One CDC OUT transfer remains owned by this adapter until it is fully
// consumed. The TX ring keeps one slot reserved for the ongoing IN transfer.
class DaemonUsbInterface final : public fp::FpInterface {
    fp::DaemonRxQueue<MAX_USB_RX_PACKETS> rx_;
    uint8_t tx_[MAX_USB_TX_PACKETS][fp::kMaxDaemonPacketSize]{};
    uint16_t sizes_[MAX_USB_TX_PACKETS]{};
    uint16_t first_ = 0, next_ = 0;
    const uint8_t* pending_ = nullptr;
    uint16_t remaining_ = 0;

    void drainOut();

public:
    uint64_t dropped = 0;
    uint32_t pauses = 0;

    DaemonUsbInterface() { daemonMasterLink = true; }
    uint8_t* allocateTxPacket() override;
    void submitTxPacket(uint8_t, uint16_t size) override;
    uint8_t* peekRxPacket(uint16_t& size, uint8_t& source) override;
    bool popRxPacket() override { return rx_.pop(); }
    uint32_t txCount() const { return fp::circularBufferLength(first_, next_, MAX_USB_TX_PACKETS); }
    uint32_t rxCount() const { return rx_.count(); }
    uint32_t& highWater() { return rx_.highWater; }
    uint32_t& completed() { return rx_.completed; }
    uint32_t& malformed() { return rx_.malformed; }

    void reset();
    void receive(const uint8_t* data, uint16_t size);
    void service();
};

extern DaemonUsbInterface daemonItf;
