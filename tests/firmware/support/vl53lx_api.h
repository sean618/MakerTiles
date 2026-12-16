#pragma once
struct VL53LX_Dev_t { I2C_HandleTypeDef* I2cHandle; unsigned I2cDevAddr; };
struct VL53LX_MultiRangingData_t {
    unsigned NumberOfObjectsFound;
    struct { uint8_t RangeStatus; int16_t RangeMilliMeter; } RangeData[4];
};
inline VL53LX_MultiRangingData_t ranges{};
inline bool rangeReady, rangeError;
inline unsigned starts;
constexpr unsigned VL53LX_TUNINGPARM_PHASECAL_PATCH_POWER = 1;
inline int VL53LX_WaitDeviceBooted(VL53LX_Dev_t*) { return rangeError; }
inline int VL53LX_DataInit(VL53LX_Dev_t*) { return 0; }
inline int VL53LX_set_tuning_parm(VL53LX_Dev_t*, unsigned, unsigned) { return 0; }
inline int VL53LX_StartMeasurement(VL53LX_Dev_t*) { ++starts; return 0; }
inline int VL53LX_GetMeasurementDataReady(VL53LX_Dev_t*, uint8_t* ready) {
    *ready = rangeReady;
    return rangeError;
}
inline int VL53LX_GetMultiRangingData(VL53LX_Dev_t*, VL53LX_MultiRangingData_t* out) {
    *out = ranges;
    return 0;
}
inline int VL53LX_ClearInterruptAndStartMeasurement(VL53LX_Dev_t*) { return 0; }
