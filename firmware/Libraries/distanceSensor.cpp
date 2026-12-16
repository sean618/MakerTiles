
#include "distanceSensor.h"
#ifdef ENABLE_DISTANCE_MODULE

#include <stdio.h>
#include <math.h>
#include <string.h>
#include <stdint.h>

#include "vl53lx_api.h"

#include "microbus/src/util.hpp"

namespace {
VL53LX_Dev_t device;
GPIO_TypeDef* shutdownPort;
uint16_t shutdownPin;
enum class Phase { Reset, Boot, Ranging };
Phase phase;
uint32_t due, lastMeasurement;
uint8_t numObjects;
int16_t distances[4];
// Retain the existing four-byte read-only field at its original wire offset.
// The previous filter was fixed at one sample.
uint32_t numFilter = 1;

void publish(const VL53LX_MultiRangingData_t* reading) {
    int16_t values[4] = {};
    unsigned count = 0;
    if (reading) {
        for (unsigned i = 0; i < reading->NumberOfObjectsFound && i < 4; ++i) {
            const auto& range = reading->RangeData[i];
            if (range.RangeStatus == 0) values[count++] = range.RangeMilliMeter;
        }
    }
    microbus::detail::InterruptGuard guard;
    memcpy(distances, values, sizeof(values));
    numObjects = count;
}

void resetSensor() {
    publish(nullptr);
    HAL_GPIO_WritePin(shutdownPort, shutdownPin, GPIO_PIN_RESET);
    phase = Phase::Reset;
    due = HAL_GetTick() + 100;
}
} // namespace

// ================================================ //

const fp::FieldEntry distanceSensorFields[] = {
   { &numObjects, "num_objects",       1,  fp::FieldDataType::Uint,  1,  fp::FieldFlags::Gettable | fp::FieldFlags::Joined,  NULL, NULL, NULL},
   { &distances,   "distances",         4,  fp::FieldDataType::Int,   2,  fp::FieldFlags::Gettable | fp::FieldFlags::Joined,  NULL, NULL, NULL},
   { &numFilter,   "num_filter_samples",  4,  fp::FieldDataType::Int,   1,  fp::FieldFlags::Gettable | fp::FieldFlags::Joined,  NULL, NULL, NULL},
};
const fp::FieldTable distanceFieldTable = {
    .fields = (fp::FieldEntry*) distanceSensorFields,
    .numFields = sizeof(distanceSensorFields)/sizeof(fp::FieldEntry)
};

void initDistanceSensor(GPIO_TypeDef* port, uint16_t pin, I2C_HandleTypeDef* i2c) {
    shutdownPort = port;
    shutdownPin = pin;
    device.I2cHandle = i2c;
    device.I2cDevAddr = 0x52;
    resetSensor();
}

void loopDistanceSensor(uint32_t ticks) {
    if (int32_t(ticks - due) < 0) return;
    if (phase == Phase::Reset) {
        HAL_GPIO_WritePin(shutdownPort, shutdownPin, GPIO_PIN_SET);
        phase = Phase::Boot;
        due = ticks + 10;
        return;
    }
    if (phase == Phase::Boot) {
        if (VL53LX_WaitDeviceBooted(&device) ||
            VL53LX_DataInit(&device) ||
            VL53LX_set_tuning_parm(&device, VL53LX_TUNINGPARM_PHASECAL_PATCH_POWER, 1) ||
            VL53LX_StartMeasurement(&device)) {
            resetSensor();
            return;
        }
        lastMeasurement = HAL_GetTick();
        phase = Phase::Ranging;
        due = lastMeasurement + 5;
        return;
    }

    due = ticks + 5;
    uint8_t ready = 0;
    if (VL53LX_GetMeasurementDataReady(&device, &ready) ||
        (!ready && ticks - lastMeasurement >= 500)) {
        resetSensor();
        return;
    }
    if (!ready) return;
    VL53LX_MultiRangingData_t reading = {};
    if (VL53LX_GetMultiRangingData(&device, &reading) ||
        VL53LX_ClearInterruptAndStartMeasurement(&device)) {
        resetSensor();
        return;
    }
    lastMeasurement = HAL_GetTick();
    publish(&reading);
}

#endif //ENABLE_DISTANCE_MODULE
