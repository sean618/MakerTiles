#pragma once
#include "Libraries/wireless.h"

namespace tileBus {
using namespace microbus::wireless;
struct Events { bool edge, validMaster; };
void init(Board& board);
void suspend();
void resume();
Events takeEvents();
void service(uint32_t now);
bool onesSeed();
void setAgentSeed(bool ones);
extern uint32_t late, errors, invalidRx, maxSetupCycles;
}
