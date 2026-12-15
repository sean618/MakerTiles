/*
 * Copyright © 2024 - 2024 Sean Bremner. All rights reserved.
 *
 * USB master board, ported to the C++ FieldProtocol + MicroBus libraries.
 *
 * Layering:
 *   - The daemon (host PC) talks to us over USB (CDC). DaemonUsbInterface
 *     adapts that link to fp::FpInterface.
 *   - The microbus (SPI) link to the field nodes is driven by the C++
 *     microbus::Master (see stm32F1SpiMaster). MicrobusInterface adapts it to
 *     fp::FpInterface.
 *   - fp::Master bridges daemon <-> microbus and also hosts this board's own
 *     fields via fp::Node.
 */

#include <cstdint>
#include <cstring>

#include "stm32f1xx_hal.h"
#include "stm32/stm32F1Usb.hpp"

#include "FieldProtocol/fpCommon.hpp"
#include "FieldProtocol/fpMaster.hpp"
#include "FieldProtocol/fpNode.hpp"
#include "microbus/microbus.hpp"
#include "microbus/src/wireless.hpp"

#include "stm32/stm32F1SpiMaster.hpp"
#include "Libraries/myAssert.h"
#include "Libraries/useful.h"

#include "project.h"

extern SPI_HandleTypeDef hspi1;
extern TIM_HandleTypeDef htim1;
extern TIM_HandleTypeDef htim2;

DaemonUsbInterface daemonItf;

// Microbus (SPI) interface

static microbus::wireless::Network<kHwMasterRxPacketEntries, MICROBUS_TX_ENTRIES> network;
static auto& master = network.wired;

class MicrobusInterface : public fp::FpInterface {
public:
    uint8_t* allocateTxPacket() override { return master.allocateTxPacket(); }
    void submitTxPacket(uint8_t dstNodeId, uint16_t packetSize) override {
        network.submitTxPacket(dstNodeId, packetSize);
    }
    uint8_t* peekRxPacket(uint16_t& numBytes, uint8_t& srcNodeId) override {
        return network.peek(numBytes, srcNodeId);
    }
    bool popRxPacket() override { return master.popRxData(); }
    uint8_t getNodeId() const override { return fp::kMasterNodeId; }
};

static MicrobusInterface microbusItf;
static fp::Master fpMaster;

static void getConnectedNodesBitField(uint8_t (&bitfield)[fp::kMaxNumNodes / 8]) {
    network.connected(bitfield);
}

// ==================================== //
// Board fields

static bool sendContinuously = false;
static uint32_t testBuffer[45 + 8] = {0};

// credits_in_use is computed on demand.
static uint8_t* getCreditsInUse(fp::FieldEntry* /*field*/, fp::FieldIndex /*fieldOffset*/,
                                fp::FieldIndex /*numFields*/) {
    static uint32_t tmpCreditsInUse;
    tmpCreditsInUse = daemonItf.rxCount()
                      + master.txBufferedFor(fp::kMasterNodeId);
    return reinterpret_cast<uint8_t*>(&tmpCreditsInUse);
}

fp::FieldEntry usbFields[] = {
    // ptr            ,                    name             span   type                       size    flags                                              setFn  getFn  units
    {  &daemonItf.dropped,                    "usb_rx_full",       1, fp::FieldDataType::Uint,      8, fp::FieldFlags::Gettable | fp::FieldFlags::Settable, nullptr, nullptr, ""},
    {  &daemonItf.highWater(),                "max_rx_level",      1, fp::FieldDataType::Uint,      4, fp::FieldFlags::Gettable | fp::FieldFlags::Settable, nullptr, nullptr, ""},
    {  &spiMaster.numSpiResets,            "numSpiResets",      1, fp::FieldDataType::Uint,      4, fp::FieldFlags::Gettable | fp::FieldFlags::Settable, nullptr, nullptr, ""},
    {  &testBuffer,                        "test_buffer",      45, fp::FieldDataType::Uint,      4, fp::FieldFlags::Gettable | fp::FieldFlags::Settable, nullptr, nullptr, ""},
    {  nullptr,                            "credits_in_use",    1, fp::FieldDataType::Uint,      4, fp::FieldFlags::Gettable,                            nullptr, getCreditsInUse, ""},
    {  &sendContinuously,                  "sendContinuously",  1, fp::FieldDataType::Boolean,   1, fp::FieldFlags::Gettable | fp::FieldFlags::Settable, nullptr, nullptr, ""},
};
fp::FieldTable usbFieldTable = {
    usbFields,
    sizeof(usbFields) / sizeof(fp::FieldEntry),
};

fp::FieldEntry transportFields[] = {
    {&daemonItf.pauses, "usb_rx_pauses", 1, fp::FieldDataType::Uint, 4, fp::FieldFlags::Gettable},
    {&daemonItf.completed(), "usb_rx_packets", 1, fp::FieldDataType::Uint, 4, fp::FieldFlags::Gettable},
    {&daemonItf.malformed(), "usb_rx_malformed", 1, fp::FieldDataType::Uint, 4, fp::FieldFlags::Gettable},
};
const fp::FieldTable transportTable{transportFields, sizeof(transportFields) / sizeof(transportFields[0])};

const fp::FieldTable* fieldTables[] = {
    &usbFieldTable,
    &assertFieldTable,
    &transportTable,
};

static fp::BoardInfo boardInfo = {
    "usb",  // boardName
    "usb",  // customName
    0,      // uniqueId
    0,      // numFields (filled in by init)
};

// ==================================== //

static uint64_t readUniqueID() {
    uint32_t tmp[3] = {HAL_GetUIDw0(), HAL_GetUIDw1(), HAL_GetUIDw2()};
    uint64_t res = tmp[0];
    res = (res << 32) | tmp[1];
    return res;
}

// Called every 0.2ms
static uint64_t txCreditsSent = 0;
extern "C" void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef* htim) {
    if (htim == &htim2) {
        if (sendContinuously) {
            fpMaster.sendFields(2, 1);
        }

        master.updateTimeUs(200);
        network.updateTimeMs(HAL_GetTick());
        // Can't write to totalTxPacketsFreed as it is accessed by a higher priority thread.
        uint64_t numTxPacketsFreed = totalTxPacketsFreed - txCreditsSent;
        myAssert(numTxPacketsFreed < 0xFFFFFFFF, "");
        fpMaster.processAllRx(network.applicationCredits(static_cast<uint8_t>(numTxPacketsFreed)));
        txCreditsSent += numTxPacketsFreed;
        daemonItf.service();
        timerCallback();
    }
}

extern "C" void boardInit() {
    boardInfo.uniqueId = readUniqueID();

    // MicroBus master: schedule kMaxScheduledSlots tx nodes per cycle.
    network.init(0, microbus::kMaxScheduledSlots);
    hwMasterInit(&master, &hspi1, 1, GPIOA, GPIO_PIN_8, &htim1);

    // Field Protocol master. It hosts this board's own fields (fieldTables) and
    // bridges the daemon (USB) and microbus (SPI) links.
    fpMaster.init(daemonItf, microbusItf, boardInfo, fieldTables,
                  sizeof(fieldTables) / sizeof(fp::FieldTable*),
                  getConnectedNodesBitField, [] { return daemonItf.txCount(); },
                  MAX_USB_RX_PACKETS, MAX_MICROBUS_TX_PACKETS,
                  [](uint8_t* data) { network.topology(data); });

    // TODO: should we be doing this here?
    myAssert(HAL_TIM_Base_Start(&htim1) == HAL_OK, "");
    myAssert(HAL_TIM_Base_Start_IT(&htim2) == HAL_OK, "");
    hwMasterStart();
}

extern "C" void boardLoop() {
}
