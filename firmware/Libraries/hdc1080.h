#pragma once
#include "project.h"

namespace temperature {

class Hdc1080 {
public:
    enum class Result { Pending, Sample, Error };
    float celsius = 0, humidity = 0;

    void init(I2C_HandleTypeDef* handle, uint32_t now);
    Result poll(uint32_t now);

private:
    enum class Phase { Probe, Start, Read };
    Phase phase = Phase::Probe;
    uint32_t due = 0;
    I2C_HandleTypeDef* i2c = nullptr;

    bool write(uint8_t* data, uint16_t size);
    bool read(uint8_t* data, uint16_t size);
    bool matches(uint8_t reg, uint16_t expected);
    Result fail(uint32_t now);
};

} // namespace temperature
