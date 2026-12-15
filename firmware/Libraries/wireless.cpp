#include "wireless.h"

#if defined(ENABLE_WIRELESS_MODULE) || defined(TEST_WIRELESS)
namespace microbus::wireless {

void WirelessFields::init(Power& p, uint64_t uid, const fp::FieldTable* diagnostics) {
    using namespace fp;
    constexpr auto rw = FieldFlags::Gettable | FieldFlags::Settable;
    fields[0] = {&p.requested, "sleep_seconds", 1, FieldDataType::Uint, 4, rw, nullptr, nullptr, "s"};
    fields[1] = {&p.fallback, "default_sleep_seconds", 1, FieldDataType::Uint, 4, rw, nullptr, nullptr, "s"};
    fields[2] = {&p.awakeSeconds, "awake_timeout_seconds", 1, FieldDataType::Uint, 4, rw, nullptr, nullptr, "s"};
    fields[3] = {&p.wakes, "wake_count", 1, FieldDataType::Uint, 4, FieldFlags::Gettable, nullptr, nullptr, ""};
    BoardInfo info{"wireless", "wireless", uid, 4};
    tables[1] = diagnostics;
    processor.init(info, tables, diagnostics ? 2 : 1, false);
    processor.setNodeId(route);
}

bool WirelessFields::consume(Message& msg) {
    if (msg.size < fp::kFpBusHeaderBytes) return true;
    auto& packet = *reinterpret_cast<fp::RawBusFieldPacket*>(msg.bytes);
    return processor.processRxPacket(packet, msg.size - fp::kFpBusHeaderBytes);
}

void WirelessFields::produce(Message& msg) {
    if (!processor.outstandingOutgoingResponses()) return;
    auto& packet = *reinterpret_cast<fp::RawBusFieldPacket*>(msg.bytes);
    msg.route = route;
    uint16_t n = 0;
    processor.processOutgoingResponses(packet, n);
    msg.size = fp::kFpBusHeaderBytes + n;
}
} // namespace microbus::wireless
#endif

#ifdef ENABLE_WIRELESS_MODULE
#include "stm32/stm32Wireless.h"

namespace {
using namespace microbus::wireless;
Board board;
Power power;
Detector detector;
const WirelessBusConfig* bus;
const Nrf24Config* radio;
const fp::FieldTable* diagnostics;
uint64_t uid;
uint32_t previousUs, retryUs;
bool online, transmitting;
Payload data;

void resetRadio() {
    transmitting = false;
    online = initNrf24(radio);
    const auto now = wirelessBus::micros();
    board.resetRadio(now);
    retryUs = now + 250000;
}

void changeRole(Role next) {
    wirelessBus::suspend();
    board.select(next, uid, &power, diagnostics);
    if (online) online = nrf24Listen();
    transmitting = false;
    previousUs = wirelessBus::micros();
    board.resetRadio(previousUs);
    if (next == Role::Agent) power.begin(previousUs);
    wirelessBus::resume(board);
}

bool radioTick(uint32_t t) {
    switch (pollNrf24(data.data())) {
    case NRF_FAILURE:
        return false;
    case NRF_SENT:
        transmitting = false;
        break;
    case NRF_RECEIVED:
        // Approximate SPI load to RX_DR time at 1 Mbit/s.
        board.receiveRadio(&data, t - 510);
        break;
    case NRF_IDLE:
        break;
    }
    if (!board.radioDue(t)) return true;
    if (transmitting && !nrf24Listen()) return false;
    transmitting = board.beginRadio(data, t);
    return !transmitting || nrf24Transmit(data.data());
}

void sleepAgent(uint32_t seconds) {
    wirelessBus::suspend();
    board.select(Role::Listening, 0);
    const bool poweredDown = nrf24PowerDown();
    softAssert(poweredDown, "Radio power down");
    if (wirelessBus::sleep(seconds, *bus)) ++power.wakes;
    else softAssert(false, "RTC wake");
    resetRadio();
    detector = {};
    detector.observe(wirelessBus::micros(), true, false);
    wirelessBus::resume(board);
}
} // namespace

void initWireless(const WirelessBusConfig& wire, const Nrf24Config& rf,
                  uint64_t identity, const fp::FieldTable* fields) {
    bus = &wire;
    radio = &rf;
    uid = identity;
    diagnostics = fields;
    HAL_Delay(100); // nRF24 power-on reset
    wirelessBus::init(wire);
    resetRadio();
    wirelessBus::resume(board);
}

void wirelessPacketStart(uint16_t pin) {
    wirelessBus::packetStart(pin);
}

void loopWireless() {
    const auto events = wirelessBus::takeEvents();
    const auto now = wirelessBus::micros();
    const auto role = detector.observe(now, events.externalStart, events.validMaster);
    if (role != board.role()) {
        changeRole(role);
        return;
    }
    if (role == Role::Listening) return;
    if (role == Role::Controller) board.controller().wired.updateTimeUs(now - previousUs);
    previousUs = now;
    if (online) {
        if (!radioTick(now)) {
            online = false;
            retryUs = now + 250000;
            softAssert(false, "Radio transfer");
        }
    } else if (int32_t(now - retryUs) >= 0) {
        resetRadio();
    }
    if (role == Role::Controller) {
        wirelessBus::serviceController(board);
        return;
    }
    wirelessBus::localSlot(board, wirelessBus::micros());
    board.service();
    const auto seconds = power.poll(now, board.agent().drained() && !transmitting);
    if (seconds) sleepAgent(seconds);
}
#endif
