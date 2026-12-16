
#include "temperatureSensor.h"
#ifdef ENABLE_TEMPERATURE_MODULE

#include <stdio.h>
#include <math.h>
#include <string.h>
#include <stdint.h>
#include "External/tmp102.h"

typedef struct sTemperatureSensorDriver {
    tmp102_device dev;
    float temperature;
} TemperatureSensorDriver;

static TemperatureSensorDriver tempDrv = {};

// ================================================ //

const fp::FieldEntry temperatureSensorFields[] = {
   { &tempDrv.temperature, "temperature",       1,  fp::FieldDataType::Float,  4,  fp::FieldFlags::Gettable,  NULL, NULL, NULL},
};
const fp::FieldTable temperatureSensorFieldTable = {
    .fields = (fp::FieldEntry*) temperatureSensorFields,
    .numFields = sizeof(temperatureSensorFields)/sizeof(fp::FieldEntry)
};

// ======================== //



void initTemperatureSensor(I2C_HandleTypeDef *hi2c) {
    myAssert(HAL_OK == tmp102Initialize(&tempDrv.dev, hi2c, TMP102_ADD0_GROUND), "");
}

void loopTemperatureSensor(uint32_t ticks) {
    static uint32_t nextTicks = 0;
    if (ticks > nextTicks) {
        nextTicks = ticks + 10;
        myAssert(HAL_OK == tmp102UpdateCachedTemperatureRegister(&tempDrv.dev), "");
        tempDrv.temperature = tmp102GetTemperature(&tempDrv.dev, TMP102_TEMPERATURE_REG);
    }
}

#elif defined(ENABLE_HDC1080_MODULE)
#include "hdc1080.h"
#include "microbus/src/util.hpp"
#include <limits>

namespace {
temperature::Hdc1080 sensor;
constexpr float invalid = std::numeric_limits<float>::quiet_NaN();
float celsius = invalid, humidity = invalid;
uint32_t samples = 0, errors = 0;
using namespace fp;
constexpr auto ro = FieldFlags::Gettable;
FieldEntry fields[] = {
    {&celsius, "temperature", 1, FieldDataType::Float, 4, ro, nullptr, nullptr, "degC"},
    {&humidity, "humidity", 1, FieldDataType::Float, 4, ro, nullptr, nullptr, "%RH"},
    {&samples, "sample_count", 1, FieldDataType::Uint, 4, ro},
    {&errors, "sensor_errors", 1, FieldDataType::Uint, 4, ro},
};
}

const fp::FieldTable temperatureSensorFieldTable{fields, sizeof(fields) / sizeof(fields[0])};

void initTemperatureSensor(I2C_HandleTypeDef* i2c) {
    sensor.init(i2c, HAL_GetTick());
}

void loopTemperatureSensor(uint32_t ticks) {
    const auto result = sensor.poll(ticks);
    if (result == temperature::Hdc1080::Result::Pending) return;
    // Publish a complete pair to the MicroBus timer interrupt.
    microbus::detail::InterruptGuard guard;
    if (result == temperature::Hdc1080::Result::Sample) {
        celsius = sensor.celsius;
        humidity = sensor.humidity;
        ++samples;
    } else {
        celsius = humidity = invalid;
        ++errors;
    }
}
#endif
