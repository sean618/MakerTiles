#pragma once
#include "wifiPacket.hpp"

namespace network {
void stop();
void exchange(const tilewifi::Datagram& tx, tilewifi::Datagram& rx);
}
