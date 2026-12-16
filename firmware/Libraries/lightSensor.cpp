#include "lightSensor.h"

#ifdef ENABLE_LIGHT_SENSOR_MODULE

#include "microbus/src/util.hpp"
#include <cstring>

namespace {
// LTR-381RGB-01, ALS_CS_GAIN codes 0 through 4.
constexpr uint16_t address = 0x53 << 1;
constexpr uint16_t gains[] = {1, 3, 6, 9, 18};
constexpr uint32_t invalid = 0xffffff; // outside the 20-bit ADC range
struct {
    I2C_HandleTypeDef* bus;
    uint16_t gain;
    uint32_t ambientLow, ambientHigh, red, green, blue, ir;
    uint32_t due, lastSample;
    bool configured;
} lightDrv;

bool writeRegister(uint8_t reg, uint8_t value) {
    return HAL_I2C_Mem_Write(lightDrv.bus, address, reg, I2C_MEMADD_SIZE_8BIT,
                             &value, 1, 10) == HAL_OK;
}

bool readRegisters(uint8_t reg, uint8_t* data, uint8_t length) {
    return HAL_I2C_Mem_Read(lightDrv.bus, address, reg, I2C_MEMADD_SIZE_8BIT,
                            data, length, 10) == HAL_OK;
}

// Protocol writes run in a timer interrupt. Defer all I2C work to boardLoop.
bool setGain(fp::FieldEntry*, fp::FieldIndex, fp::FieldIndex, uint8_t* data) {
    uint16_t gain;
    std::memcpy(&gain, data, sizeof(gain));
    for (auto allowed : gains) {
        if (gain == allowed) {
            lightDrv.gain = gain;
            return true;
        }
    }
    return rejectFieldWrite("Invalid light gain");
}

uint32_t convert(const uint8_t* data) {
    return ((data[2] & 0x0fU) << 16) | (data[1] << 8) | data[0];
}

void invalidate(uint32_t retryAt) {
    microbus::detail::InterruptGuard guard;
    lightDrv.configured = false;
    lightDrv.due = retryAt;
    lightDrv.ambientLow = lightDrv.ambientHigh = invalid;
    lightDrv.red = lightDrv.green = lightDrv.blue = lightDrv.ir = invalid;
}

bool configure() {
    uint8_t id, status;
    return readRegisters(0x06, &id, 1) && id == 0xc2 &&
           readRegisters(0x07, &status, 1) && // clear the power-on flag
           writeRegister(0x04, 0x22) && writeRegister(0x00, 0x06);
}
} // namespace

fp::FieldEntry lightFields[] = {
    {&lightDrv.gain,        "gain",          1, fp::FieldDataType::Uint,   2,  fp::FieldFlags::Gettable | fp::FieldFlags::Settable, &setGain, NULL, NULL},
    {&lightDrv.ambientLow,  "ambient_low",   1, fp::FieldDataType::Uint,   3,  fp::FieldFlags::Gettable, NULL, NULL, NULL},
    {&lightDrv.ambientHigh, "ambient_high",  1, fp::FieldDataType::Uint,   3,  fp::FieldFlags::Gettable, NULL, NULL, NULL},
    {&lightDrv.red,         "red",           1, fp::FieldDataType::Uint,   3,  fp::FieldFlags::Gettable, NULL, NULL, NULL},
    {&lightDrv.green,       "green",         1, fp::FieldDataType::Uint,   3,  fp::FieldFlags::Gettable, NULL, NULL, NULL},
    {&lightDrv.blue,        "blue",          1, fp::FieldDataType::Uint,   3,  fp::FieldFlags::Gettable, NULL, NULL, NULL},
    {&lightDrv.ir,          "ir",            1, fp::FieldDataType::Uint,   3,  fp::FieldFlags::Gettable, NULL, NULL, NULL},
    
};
const fp::FieldTable lightSensorFieldTable = {
    .fields = (fp::FieldEntry*) lightFields,
    .numFields = sizeof(lightFields)/sizeof(fp::FieldEntry)
};


void initLightSensor(I2C_HandleTypeDef* i2c) {
    lightDrv.bus = i2c;
    lightDrv.gain = 3;
    invalidate(HAL_GetTick());
}

void loopLightSensor(uint32_t ticks) {
    static uint16_t appliedGain;
    if (int32_t(ticks - lightDrv.due) < 0) return;
    lightDrv.due = ticks + 100;
    const uint16_t gain = lightDrv.gain;
    if (!lightDrv.configured || appliedGain != gain) {
        uint8_t code = 0;
        while (code < 5 && gains[code] != gain) ++code;
        if (code == 5 || (!lightDrv.configured && !configure()) || !writeRegister(0x05, code)) {
            invalidate(ticks + 1000);
            return;
        }
        lightDrv.configured = true;
        lightDrv.lastSample = ticks;
        appliedGain = gain;
        return;
    }

    uint8_t status, data[12];
    if (!readRegisters(0x07, &status, 1) || (status & 0x20)) {
        invalidate(ticks + 1000);
        return;
    }
    if (!(status & 0x08)) {
        if (ticks - lightDrv.lastSample >= 1000) invalidate(ticks + 1000);
        return;
    }
    if (!readRegisters(0x0a, data, sizeof(data))) {
        invalidate(ticks + 1000);
        return;
    }
    microbus::detail::InterruptGuard guard;
    lightDrv.ir = convert(data);
    lightDrv.green = convert(data + 3);
    lightDrv.red = convert(data + 6);
    lightDrv.blue = convert(data + 9);
    // Preserve the original IR and green aliases at their wire indices.
    lightDrv.ambientLow = lightDrv.ir;
    lightDrv.ambientHigh = lightDrv.green;
    lightDrv.lastSample = ticks;
}

#endif
