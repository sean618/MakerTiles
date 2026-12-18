#pragma once
#include "Libraries/wireless.h"

namespace network {
using namespace microbus::wireless;
void configure(Role role, uint64_t uid);
void service(Board& board, uint32_t now);
}
