#include "project.h"
#ifdef ENABLE_HDC1080_MODULE
#include "hdc1080.h"

namespace temperature {
namespace {
constexpr uint16_t address = 0x40 << 1;
constexpr uint32_t timeoutMs = 5;
constexpr uint32_t intervalMs = 1000;
constexpr uint32_t conversionMs = 20;

uint16_t word(const uint8_t* p) { return (p[0] << 8) | p[1]; }
}

void Hdc1080::init(I2C_HandleTypeDef* handle, uint32_t now) {
    i2c = handle;
    phase = Phase::Probe;
    due = now + 20; // Allow 15 ms for power-up.
}

bool Hdc1080::write(uint8_t* data, uint16_t size) {
    return HAL_I2C_Master_Transmit(i2c, address, data, size, timeoutMs) == HAL_OK;
}

bool Hdc1080::read(uint8_t* data, uint16_t size) {
    return HAL_I2C_Master_Receive(i2c, address, data, size, timeoutMs) == HAL_OK;
}

bool Hdc1080::matches(uint8_t reg, uint16_t expected) {
    uint8_t bytes[2];
    return write(&reg, 1) && read(bytes, 2) && word(bytes) == expected;
}

Hdc1080::Result Hdc1080::fail(uint32_t now) {
    phase = Phase::Probe;
    due = now + intervalMs;
    return Result::Error;
}

// Start a paired 14-bit acquisition, then leave the bus free until ready.
Hdc1080::Result Hdc1080::poll(uint32_t now) {
    if (int32_t(now - due) < 0) return Result::Pending;
    if (phase == Phase::Read) {
        uint8_t bytes[4];
        if (!read(bytes, 4)) return fail(now);
        celsius = word(bytes) * (165.0f / 65536) - 40;
        humidity = word(bytes + 2) * (100.0f / 65536);
        due = now + intervalMs - conversionMs;
        phase = Phase::Start;
        return Result::Sample;
    }
    if (phase == Phase::Probe) {
        uint8_t config[] = {0x02, 0x10, 0x00};
        if (!matches(0xfe, 0x5449) || !matches(0xff, 0x1050) ||
            !write(config, 3)) return fail(now);
    }
    uint8_t trigger = 0;
    if (!write(&trigger, 1)) return fail(now);
    phase = Phase::Read;
    due = now + conversionMs;
    return Result::Pending;
}

} // namespace temperature
#endif
