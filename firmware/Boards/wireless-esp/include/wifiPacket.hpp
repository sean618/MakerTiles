#pragma once
#include <stdint.h>

// One UDP datagram per turn. The controller advertises the observed
// wired SPI CRC seed so that the remote master uses the same convention.
namespace tilewifi {
enum Side : uint8_t { controller = 1, agent = 2 };
struct alignas(4) Datagram {
    uint8_t version, side, present, onesSeed;
    uint8_t frame[188];
    uint16_t length, checksum;

    uint16_t crc() const {
        // CRC-16/CCITT-FALSE, byte at a time without a lookup table.
        auto bytes = reinterpret_cast<const uint8_t*>(this);
        uint16_t state = 0xffff;
        for (unsigned i = 0; i < sizeof(*this) - 2; ++i) {
            uint8_t x = (state >> 8) ^ bytes[i];
            x ^= x >> 4;
            state = (state << 8) ^ (x << 12) ^ (x << 5) ^ x;
        }
        return state;
    }
    void seal(Side from, uint16_t bytes) {
        version = 1;
        side = from;
        present = bytes != 0;
        length = bytes;
        checksum = crc();
    }
    bool valid() const {
        return version == 1 && (side == controller || side == agent) &&
               onesSeed <= 1 && length <= sizeof(frame) && present == (length != 0) &&
               checksum == crc();
    }
};
static_assert(sizeof(Datagram) == 196, "UDP layout");
}
