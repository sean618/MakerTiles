#include "wifiLink.hpp"
#include "tileBus.hpp"
#include "network.hpp"
#include <Arduino.h>
#include <WiFi.h>

namespace {
using namespace microbus::wireless;
Board board;
Detector detector;
uint64_t uid;
uint32_t previous, lastRadio, lastYield;
tilewifi::Datagram incoming, outgoing;
fp::FieldEntry fields[] = {
    {&tileBus::late, "late_slots", 1, fp::FieldDataType::Uint, 4, fp::FieldFlags::Gettable},
    {&tileBus::invalidRx, "invalid_rx", 1, fp::FieldDataType::Uint, 4, fp::FieldFlags::Gettable},
    {&tileBus::maxSetupCycles, "max_setup_cycles", 1, fp::FieldDataType::Uint, 4, fp::FieldFlags::Gettable},
    {&tileBus::errors, "dma_errors", 1, fp::FieldDataType::Uint, 4, fp::FieldFlags::Gettable}
};
fp::FieldTable diagnostics{fields, 4};

void selectRole(Role role) {
    tileBus::suspend();
    board.select(role, uid, &diagnostics);
    incoming = {};
    previous = lastRadio = micros();
    tileBus::resume();
    if (role == Role::Listening) network::stop();
}
}

void setup() {
    WiFi.persistent(false);
    uid = ESP.getEfuseMac();
    tileBus::init(board);
    // Start the quiet interval here, even if USB boot took over 250 ms.
    detector.observe(micros(), true, false);
}

void loop() {
    auto events = tileBus::takeEvents();
    uint32_t now = micros();
    auto role = detector.observe(now, events.edge, events.validMaster);
    if (role != board.role()) {
        selectRole(role);
        return;
    }
    if (role == Role::Listening) {
        delay(1);
        return;
    }
    if (role == Role::Controller) {
        microbus::detail::InterruptGuard guard;
        board.controller().wired.updateTimeUs(now - previous);
    }
    previous = now;
    tileBus::service(now);
    if (now - lastRadio >= BoardFrame::slotUs) {
        if (role == Role::Agent && incoming.valid() && incoming.side == tilewifi::controller)
            tileBus::setAgentSeed(incoming.onesSeed);
        WifiLink::tick(board, now - lastRadio, incoming, outgoing);
        lastRadio = now;
        if (role == Role::Controller && tileBus::onesSeed()) {
            outgoing.onesSeed = 1;
            outgoing.checksum = outgoing.crc();
        }
        network::exchange(outgoing, incoming);
    }
    // Leave time for the single-core idle task even with a saturated link.
    if (now - lastYield >= 20000) {
        lastYield = now;
        delay(1);
    }
}
