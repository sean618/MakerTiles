#include "wireless.h"

#if defined(ENABLE_WIRELESS_MODULE) || defined(TEST_WIRELESS)
namespace microbus::wireless {

void WirelessFields::init(uint64_t uid, const fp::FieldTable* diagnostics) {
    using namespace fp;
    BoardInfo info{"wireless", "wireless", uid, 0};
    table = diagnostics;
    processor.init(info, &table, 1, false);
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

#if defined(ENABLE_WIRELESS_MODULE) && !defined(WIRELESS_ESP)
#include "stm32/stm32Wireless.h"

namespace {
using namespace microbus::wireless;
Board board;
Detector detector;
const Nrf24Config* radio;
const fp::FieldTable* diagnostics;
uint64_t uid;
uint32_t previousUs, retryUs;
bool online, transmitting;
Payload data;

// SWD diagnostics. Measure foreground time through TX_DS and return to RX,
// including any wired interrupts. No logging or additional radio traffic.
struct RadioTiming {
    uint32_t sent, totalUs, longestUs, overruns, restarts, packets, skipped, fullBursts;
    int32_t minGapUs;
    uint32_t shortReplies;
    int32_t minReplyGapUs;
    uint32_t received;  // hardware CRC passed, before schedule/sequence checks
};
volatile RadioTiming radioTiming{};
uint32_t txStartUs;
bool shortReply;

void resetRadio() {
    transmitting = false;
    online = initNrf24(radio);
    const auto now = wirelessBus::micros();
    board.resetRadio(now);
    retryUs = now + 250000;
}

void changeRole(Role next) {
    wirelessBus::suspend();
    board.select(next, uid, diagnostics);
    if (next != Role::Listening && !online) resetRadio();
    else if (online) online = nrf24Listen();
    transmitting = false;
    previousUs = wirelessBus::micros();
    board.resetRadio(previousUs);

    wirelessBus::resume(board);
}

bool fillTxFifo() {
    // With space in the FIFO, at most two packets are ahead of us.
    // Once three have been loaded, space proves at least one has
    // finished. A continuously busy FIFO no longer needs TX startup.
    while (board.hasBurstCapacity()) {
        bool space = false, empty = false;
        if (!nrf24TxSpace(&space, &empty)) return false;
        const auto drainUs = board.fifoPrimed() && !empty
            ? WirelessBuffers::runningDrainUs : WirelessBuffers::fifoDrainUs;
        if (!space || !board.canTransmit(wirelessBus::micros(), drainUs)) break;
        if (!board.nextBurstPacket(data)) break;
        if (!nrf24Append(data.data())) return false;
        radioTiming.packets++;
        if (!board.hasBurstCapacity()) radioTiming.fullBursts++;
    }
    return true;
}

bool radioTick(uint32_t t) {
    switch (pollNrf24(data.data())) {
    case NRF_FAILURE:
        return false;
    case NRF_SENT: {
        const auto completed = wirelessBus::micros();
        const uint32_t elapsed = completed - txStartUs;
        const auto gap = board.remainingUs(completed);
        if (!radioTiming.sent || gap < radioTiming.minGapUs) radioTiming.minGapUs = gap;
        if (shortReply) {
            if (!radioTiming.shortReplies || gap < radioTiming.minReplyGapUs)
                radioTiming.minReplyGapUs = gap;
            radioTiming.shortReplies++;
        }
        radioTiming.sent++;
        radioTiming.totalUs += elapsed;
        if (elapsed > radioTiming.longestUs) radioTiming.longestUs = elapsed;
        if (transmitting && gap < int32_t(WirelessBuffers::guardUs)) radioTiming.overruns++;
        transmitting = false;
        break;
    }
    case NRF_RECEIVED:
        radioTiming.received++;
        board.receiveRadio(&data, t - WirelessBuffers::rxDelayUs);
        break;
    case NRF_IDLE:
        break;
    }
    t = wirelessBus::micros();
    if (transmitting) {
        if (board.canTransmit(t, 0)) return fillTxFifo();
        // A stuck FIFO must not leak a packet into the next owner's turn.
        radioTiming.overruns++;
        transmitting = false;
        if (!nrf24Listen()) return false;
    }
    if (!board.radioDue(t)) return true;
    if (board.role() == Role::Controller)
        radioTiming.restarts = board.controller().radio.txWindowRestarts();
    txStartUs = t;
    if (!board.beginRadio(data, t)) return true;
    shortReply = board.remainingUs(t) <= int32_t(WirelessBuffers::ackSlotUs) &&
                 compact::type(data) == microbus::PacketType::NodeEmpty;
    const auto budget = shortReply
        ? WirelessBuffers::ackBudgetUs : WirelessBuffers::firstPacketUs;
    if (!board.canTransmit(wirelessBus::micros(), budget)) {
        radioTiming.skipped++;
        return true; // MicroBus will retry any unacknowledged packet.
    }
    if (!nrf24Transmit(data.data())) return false;
    transmitting = true;
    radioTiming.packets++;
    return fillTxFifo();
}

} // namespace

void initWireless(const WirelessBusConfig& wire, const Nrf24Config& rf,
                  uint64_t identity, const fp::FieldTable* fields) {
    radio = &rf;
    uid = identity;
    diagnostics = fields;
    HAL_Delay(100); // nRF24 power-on reset
    wirelessBus::init(wire);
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
    // During the last packet, prioritise TX_DS and the return to RX.
    // PS interrupts still arm the next wired DMA transfer as usual.
    if (transmitting && !board.canTransmit(wirelessBus::micros(), WirelessBuffers::packetUs))
        return;
    if (role == Role::Controller) {
        wirelessBus::serviceController(board);
        board.controller().stageDownlink();
        return;
    }
    // A wired PS pulse holds the foreground for at least 50 us. Defer
    // that pulse if its setup would run into the next radio deadline.
    const auto localNow = wirelessBus::micros();
    if (!online || !board.radioDue(localNow + WirelessBuffers::localSetupUs))
        wirelessBus::localSlot(board, localNow);
    board.service();
}
#endif
