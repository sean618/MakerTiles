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

// Allow for radio turnaround and SPI loading on the G030. The two
// alternatives share RAM and are reconstructed on every role change.
using BoardFrame = Frame<32, 1000, 4>;
using BoardAgent = Agent<BoardFrame, true>;
using BoardController = Controller<2, BoardFrame, 1, true>;

class Board {
    union {
        BoardController controller_;
        BoardAgent agent_;
    };
    Role role_ = Role::Listening;
public:
    Board() {}
    Board(const Board&) = delete;
    Board& operator=(const Board&) = delete;
    Role role() const { return role_; }
    BoardController& controller() { return controller_; }
    BoardAgent& agent() { return agent_; }

    void select(Role next, uint64_t uid) {
        if (next == role_) return;
        if (role_ == Role::Controller) controller_.~BoardController();
        if (role_ == Role::Agent) agent_.~BoardAgent();
        if (next == Role::Controller) {
            new (&controller_) BoardController{};
            controller_.init(uid);
        }
        if (next == Role::Agent) {
            new (&agent_) BoardAgent{};
            agent_.init(uid);
        }
        role_ = next;
    }
    void service() {
        if (role_ == Role::Controller) controller_.service();
        if (role_ == Role::Agent) agent_.service();
    }
};
} // namespace microbus::wireless
