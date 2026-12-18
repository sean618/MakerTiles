#pragma once

#include "microbus/src/wireless.hpp"
#include <new>

namespace microbus::wireless {

// PS is a physical indication of another bus driver, even when its data
// cannot be decoded. Never promote a busy or malformed bus to local master.
enum class Role : uint8_t { Listening, Controller, Agent };

class Detector {
    uint32_t lastEdge_ = 0, lastValid_ = 0;
    uint8_t good_ = 0;
public:
    static constexpr uint32_t quietUs = 250000;
    Role role = Role::Listening;

    static bool isMasterFrame(const Packet& frame, bool crcOK) {
        if (!crcOK || protocolVersion(&frame) != kProtocolVersion ||
            dataSize(&frame) > kMaxDataSize) return false;
        const auto size = dataSize(&frame);
        switch (packetType(&frame)) {
            case PacketType::MasterData: return size != 0;
            case PacketType::MasterReset:
            case PacketType::MasterEmpty: return size == 0;
            case PacketType::NewNodeResponse: return size && size % kNewNodeEntrySize == 0;
            default: return false;
        }
    }

    Role observe(uint32_t now, bool externalPS, bool validMaster) {
        if (externalPS) {
            lastEdge_ = now;
            if (role == Role::Agent) role = Role::Listening;
        }
        if (validMaster) {
            if (now - lastValid_ > 10000) good_ = 0;
            lastValid_ = lastEdge_ = now;
            if (good_ < 3) ++good_;
            if (good_ == 3) role = Role::Controller;
        }
        if (role == Role::Controller && now - lastValid_ >= quietUs)
            role = Role::Listening;
        if (role == Role::Listening && now - lastEdge_ >= quietUs) {
            role = Role::Agent;
            good_ = 0;
        }
        return role;
    }
};

// Drivers must release the bus and stop DMA before changing the active role.
template <typename Profile, typename Endpoint>
class WirelessBoard {
public:
    using FrameType = typename Profile::Radio;
    using AgentBase = Agent<FrameType, Profile>;
    using ControllerType = Controller<Profile::agents, FrameType, Profile::depth, Profile>;
    struct AgentType : AgentBase {
        Endpoint fields;
        bool enabled = false;
        void service() { AgentBase::service(enabled ? &fields : nullptr); }
    };
private:
    union {
        ControllerType controller_;
        AgentType agent_;
        Packet probe_;
    };
    Role role_ = Role::Listening;
    enum class Grant : uint8_t { None, Full, Ack };
    Grant nextGrant_ = Grant::None;
    uint8_t backlog_ = 0;
    bool awaitingRadio_ = false;
    uint8_t txLeft_ = 0, rxLeft_ = 0;
    NodeId burstSource_ = kInvalidNode;
    uint32_t nextRadioUs_ = 0;
public:
    WirelessBoard() : probe_{} {}
#if __cplusplus < 202002L
    // ESP32 Arduino 2.x uses GCC 8. The constrained default destructor below
    // keeps the STM32 build trivially destructible with no atexit registration.
    ~WirelessBoard() { select(Role::Listening, 0); }
#else
    ~WirelessBoard() requires (!std::is_trivially_destructible_v<AgentType>) {
        select(Role::Listening, 0);
    }
    ~WirelessBoard() = default;
#endif
    WirelessBoard(const WirelessBoard&) = delete;
    WirelessBoard& operator=(const WirelessBoard&) = delete;
    Role role() const { return role_; }
    ControllerType& controller() { return controller_; }
    AgentType& agent() { return agent_; }
    Packet& probe() { return probe_; }

    void select(Role next, uint64_t uid, const typename Endpoint::Table* diagnostics = nullptr) {
        if (next == role_) return;
        if (role_ == Role::Controller) controller_.~ControllerType();
        if (role_ == Role::Agent) agent_.~AgentType();
        switch (next) {
            case Role::Listening:
                new (&probe_) Packet{};
                break;
            case Role::Controller:
                new (&controller_) ControllerType{};
                controller_.init(uid);
                controller_.slot.passive = true;
                break;
            case Role::Agent:
                new (&agent_) AgentType{};
                agent_.init(uid, 1, diagnostics != nullptr);
                agent_.enabled = diagnostics != nullptr;
                if (diagnostics) agent_.fields.init(uid, diagnostics);
                agent_.slot.enableDiscovery(uid);
                break;
        }
        role_ = next;
        nextGrant_ = Grant::None;
        backlog_ = 0;
        awaitingRadio_ = false;
        txLeft_ = rxLeft_ = 0;
    }

    void resetRadio(uint32_t nowUs) {
        nextGrant_ = Grant::None;
        backlog_ = 0;
        awaitingRadio_ = false;
        txLeft_ = rxLeft_ = 0;
        nextRadioUs_ = nowUs;
    }
    bool radioDue(uint32_t nowUs) const {
        return role_ != Role::Listening && int32_t(nowUs - nextRadioUs_) >= 0;
    }

    // Close a missing reply exactly once. A late foreground loop skips
    // missed deadlines instead of transmitting several frames back to back.
    bool beginRadio(Payload& out, uint32_t nowUs) {
        if (awaitingRadio_) receiveRadio(nullptr, nowUs);
        if (role_ == Role::Listening) return false;
        const auto grant = nextGrant_;
        nextGrant_ = Grant::None;
        const auto duration = grant == Grant::Ack ? Profile::ackSlotUs : FrameType::slotUs;
        if (nowUs - nextRadioUs_ >= duration) nextRadioUs_ = nowUs;
        nextRadioUs_ += duration;
        const bool send = role_ == Role::Controller
            ? controller_.beginRadio(out, duration)
            : agent_.slot.begin(agent_.radio, out, nowUs, duration, grant != Grant::None);
        // The published schedule starts two slots ahead. After transmission
        // currentTxNode is the owner of the immediate reply.
        if (send && role_ == Role::Controller && compact::type(out) == PacketType::MasterData) {
            const auto owner = controller_.radio.currentTxNode;
            if (valid(owner) && owner <= Profile::agents && !(backlog_ & (1u << owner))) {
                compact::grantShortReply(out);
                nextGrant_ = Grant::Ack;
            }
        }
        txLeft_ = rxLeft_ = 0;
        if (send && (compact::type(out) == PacketType::MasterData ||
                     compact::type(out) == PacketType::NodeData))
            txLeft_ = Profile::burstPackets - 1;
        awaitingRadio_ = !send;
        return send;
    }
    // The caller must have FIFO space and enough time for delivery before
    // asking for another packet. Never advance the schedule a second time.
    bool fifoPrimed() const { return Profile::burstPackets - txLeft_ >= 3; }
    bool hasBurstCapacity() const { return txLeft_ != 0; }
    bool nextBurstPacket(Payload& out) {
        if (!txLeft_) return false;
        FrameType* packet = nullptr;
        if (role_ == Role::Controller) packet = controller_.radio.nextBurstPacket();
        else if (role_ == Role::Agent) agent_.radio.halfDuplexTransmit(&packet);
        if (!packet || !dataSize(packet)) {
            txLeft_ = 0;
            return false;
        }
        --txLeft_;
        compact::pack(out, *packet, true);
        return true;
    }
    int32_t remainingUs(uint32_t nowUs) const {
        return int32_t(nextRadioUs_ - nowUs);
    }
    bool canTransmit(uint32_t nowUs, uint32_t budgetUs) const {
        return !radioDue(nowUs + budgetUs + Profile::guardUs);
    }

    void receiveRadio(const Payload* data, uint32_t boundaryUs) {
        if (data && !((*data)[2] & compact::lead)) {
            // Never synchronise to a continuation if the lead was lost.
            if (!rxLeft_) return;
            --rxLeft_;
            if (role_ == Role::Controller) {
                auto* p = controller_.radio.rxBuffer();
                if (compact::unpack(*p, *data, false, true) && p->node.srcNodeId == burstSource_)
                    controller_.radio.receiveBurstPacket();
            } else if (role_ == Role::Agent) {
                auto* p = agent_.radio.rxBuffer();
                if (compact::unpack(*p, *data, true, true)) agent_.radio.receiveBurstPacket();
            }
            return;
        }
        if (!awaitingRadio_) return;
        awaitingRadio_ = false;
        if (role_ == Role::Controller) {
            burstSource_ = controller_.radio.currentTxNode;
            if (controller_.slot.receive(controller_.radio, data) && valid(burstSource_)) {
                const auto bit = 1u << burstSource_;
                if ((*data)[4]) backlog_ |= bit;
                else backlog_ &= ~bit;
                if (compact::type(*data) == PacketType::NodeData)
                    rxLeft_ = Profile::burstPackets - 1;
            }
        } else if (role_ == Role::Agent) {
            if (agent_.slot.receive(agent_.radio, data, boundaryUs)) {
                nextRadioUs_ = agent_.slot.nextBoundaryUs();
                // A missed lead leaves no permission to transmit, even if
                // an earlier schedule still names us as the next owner.
                nextGrant_ = compact::shortReply(*data) ? Grant::Ack : Grant::Full;
                if (compact::type(*data) == PacketType::MasterData)
                    rxLeft_ = Profile::burstPackets - 1;
            }
        }
    }
    void service() {
        if (role_ == Role::Controller) controller_.service();
        if (role_ == Role::Agent) agent_.service();
    }
};
} // namespace microbus::wireless
