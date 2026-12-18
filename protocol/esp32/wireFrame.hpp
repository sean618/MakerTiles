#pragma once
#include "microbus/src/packet.hpp"

namespace microbus::esp32 {
// F103 and G030 transmit little-endian memory as 16-bit MSB-first SPI words.
// The CRC covers every word, even unused bytes after a short Microbus packet.
struct alignas(4) WireFrame {
    uint8_t bytes[kPacketSize];
};
static_assert(sizeof(WireFrame) == 192);

class WireCodec {
    uint16_t high[256]{}, low[256]{};
    uint16_t ackDelta[256]{};
    uint16_t onesDelta = 0;

    inline uint16_t next(uint16_t crc, unsigned a, unsigned b) const {
        return high[a ^ (crc >> 8)] ^ low[b ^ (crc & 255)];
    }
public:
    // Generate two DRAM tables before enabling PS. The polynomial is
    // x^16 + x^2 + x + 1 (CRCPR=7). A word needs two indexed loads.
    void init() {
        for (unsigned i = 0; i < 256; ++i) {
            uint16_t x = i;
            for (int j = 0; j < 16; ++j) x = (x << 1) ^ (x & 0x8000 ? 7 : 0);
            low[i] = x;
        }
        for (unsigned i = 0; i < 256; ++i)
            high[i] = (low[i] << 8) ^ low[low[i] >> 8];
        // ACK is the low byte of word 2 (offset 5 after byte swapping).
        // CRC is linear, so changing that one byte only needs one XOR.
        for (unsigned i = 0; i < 256; ++i) {
            uint16_t delta = low[i];
            for (unsigned j = 6; j < kDmaBytes; j += 2) delta = next(delta, 0, 0);
            ackDelta[i] = delta;
        }
        onesDelta = 0xffff;
        for (unsigned i = 0; i < kDmaBytes; i += 2) onesDelta = next(onesDelta, 0, 0);
    }

    void encode(const Packet* packet, WireFrame& out, bool ones) const {
        // Microbus can supply a header-only PacketStub. Never DMA past it.
        auto p = reinterpret_cast<const uint8_t*>(packet);
        unsigned size = packet ? kHeaderSize + dataSize(packet) : 0;
        if (size > kDmaBytes) size = 0;
        uint16_t crc = ones ? 0xffff : 0;
        for (unsigned i = 0; i < kDmaBytes; i += 2) {
            uint8_t a = i+1 < size ? p[i+1] : 0, b = i < size ? p[i] : 0;
            out.bytes[i] = a;
            out.bytes[i+1] = b;
            crc = next(crc, a, b);
        }
        out.bytes[kDmaBytes] = crc >> 8;
        out.bytes[kDmaBytes+1] = crc;
    }

    void refreshAck(WireFrame& frame, uint8_t ack) const {
        const uint16_t delta = ackDelta[frame.bytes[5] ^ ack];
        frame.bytes[5] = ack;
        frame.bytes[kDmaBytes] ^= delta >> 8;
        frame.bytes[kDmaBytes+1] ^= delta;
    }

    bool decode(const WireFrame& in, Packet& packet, bool& ones, bool learning) const {
        auto p = reinterpret_cast<uint8_t*>(&packet);
        uint16_t crc = 0;
        for (unsigned i = 0; i < kDmaBytes; i += 2) {
            uint8_t a = in.bytes[i], b = in.bytes[i+1];
            p[i] = b;
            p[i+1] = a;
            crc = next(crc, a, b);
        }
        const uint16_t delta = crc ^ ((in.bytes[kDmaBytes] << 8) | in.bytes[kDmaBytes+1]);
        // Only passive discovery can learn the initial pattern. Never
        // accept two CRCs for a frame once the link has been established.
        if (learning && (delta == 0 || delta == onesDelta)) ones = delta != 0;
        return delta == (ones ? onesDelta : 0);
    }
};
}
