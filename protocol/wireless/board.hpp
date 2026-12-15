#pragma once

#include "microbus/src/wireless.hpp"
#include <new>
#include "power.hpp"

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
    bool awaitingRadio_ = false;
    uint32_t nextRadioUs_ = 0;
public:
    WirelessBoard() : probe_{} {}
    ~WirelessBoard() requires (!std::is_trivially_destructible_v<AgentType>) {
        select(Role::Listening, 0);
    }
    ~WirelessBoard() = default;
    WirelessBoard(const WirelessBoard&) = delete;
    WirelessBoard& operator=(const WirelessBoard&) = delete;
    Role role() const { return role_; }
    ControllerType& controller() { return controller_; }
    AgentType& agent() { return agent_; }
    Packet& probe() { return probe_; }

    void select(Role next, uint64_t uid, Power* power = nullptr,
                const typename Endpoint::Table* diagnostics = nullptr) {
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
                agent_.init(uid, 1, power != nullptr);
                agent_.enabled = power != nullptr;
                if (power) agent_.fields.init(*power, uid, diagnostics);
                agent_.slot.enableWake(uid);
                break;
        }
        role_ = next;
        awaitingRadio_ = false;
    }

    void resetRadio(uint32_t nowUs) {
        awaitingRadio_ = false;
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
        if (nowUs - nextRadioUs_ >= FrameType::slotUs) nextRadioUs_ = nowUs;
        nextRadioUs_ += FrameType::slotUs;
        const bool send = role_ == Role::Controller
            ? controller_.slot.begin(controller_.radio, out)
            : agent_.slot.begin(agent_.radio, out, nowUs);
        awaitingRadio_ = !send;
        return send;
    }
    void receiveRadio(const Payload* data, uint32_t boundaryUs) {
        if (!awaitingRadio_) return;
        awaitingRadio_ = false;
        if (role_ == Role::Controller) {
            controller_.slot.receive(controller_.radio, data);
        } else {
            agent_.slot.receive(agent_.radio, data, boundaryUs);
            if (data) nextRadioUs_ = agent_.slot.nextBoundaryUs();
        }
    }
    void service() {
        if (role_ == Role::Controller) controller_.service();
        if (role_ == Role::Agent) agent_.service();
    }
};
} // namespace microbus::wireless
