#include "battery.h"

#if defined(ENABLE_BATTERY_MODULE) || defined(BATTERY_FIELDS_ONLY)
#include "batteryGauge.h"

namespace battery {
Power power;
}

namespace {
using battery::power;
battery::Gauge gauge;

// Preserve all existing field indices, including sleep and diagnostics.
using fp::FieldEntry;
using fp::FieldDataType;
using fp::FieldFlags;
constexpr auto ro = FieldFlags::Gettable;
constexpr auto rw = ro | FieldFlags::Settable;
FieldEntry batteryFields[] = {
    {&gauge.charged, "charged", 1, FieldDataType::Boolean, 1, ro},
    {&gauge.charging, "charging", 1, FieldDataType::Boolean, 1, ro},
    {&gauge.mv, "voltagemv", 1, FieldDataType::Uint, 4, ro, nullptr, nullptr, "mV"},
    {&gauge.ma, "currentma", 1, FieldDataType::Uint, 4, ro, nullptr, nullptr, "mA"},
    {&gauge.level, "level", 1, FieldDataType::Uint, 4, ro, nullptr, nullptr, "percent"},
    {&power.requested, "sleep_seconds", 1, FieldDataType::Uint, 4, rw, nullptr, nullptr, "s"},
    {&power.fallback, "default_sleep_seconds", 1, FieldDataType::Uint, 4, rw, nullptr, nullptr, "s"},
    {&power.awakeSeconds, "awake_timeout_seconds", 1, FieldDataType::Uint, 4, rw, nullptr, nullptr, "s"},
    {&power.wakes, "wake_count", 1, FieldDataType::Uint, 4, ro},
    {&power.lastAwakeMs, "last_awake_ms", 1, FieldDataType::Uint, 4, ro, nullptr, nullptr, "ms"},
    {&power.wakeReason, "wake_reason", 1, FieldDataType::Uint, 4, ro},
    {&power.untilButton, "sleep_until_button", 1, FieldDataType::Boolean, 1, rw},
};
FieldEntry gaugeFields[] = {
    {&gauge.present, "battery_present", 1, FieldDataType::Boolean, 1, ro},
    {&gauge.wakeMv, "wake_mv", 1, FieldDataType::Uint, 4, ro, nullptr, nullptr, "mV"},
    {&gauge.correctionMv, "sag_mv", 1, FieldDataType::Uint, 4, ro, nullptr, nullptr, "mV"},
};
}

const fp::FieldTable batteryFieldTable{batteryFields, sizeof(batteryFields) / sizeof(batteryFields[0])};
const fp::FieldTable batteryGaugeFields{gaugeFields, sizeof(gaugeFields) / sizeof(gaugeFields[0])};

#endif

#ifdef ENABLE_BATTERY_MODULE
#include "microbus/src/util.hpp"

namespace {
struct Driver {
    GPIO_TypeDef *standbyPort, *chargingPort;
    uint16_t standbyPin, chargingPin;
    const battery::Hardware* hw;
    uint32_t nextSample;
} driver{};

uint32_t adcValues[2];
volatile bool ready;
bool pending;

uint32_t cellMv() { return 6600 * adcValues[1] / 4096; }

void observeCharger(uint32_t now) {
    gauge.observePins(now,
        HAL_GPIO_ReadPin(driver.chargingPort, driver.chargingPin) == GPIO_PIN_RESET,
        HAL_GPIO_ReadPin(driver.standbyPort, driver.standbyPin) == GPIO_PIN_RESET);
}

} // namespace

void initialiseBattery(GPIO_TypeDef* standby, uint16_t standbyPin,
                       GPIO_TypeDef* charging, uint16_t chargingPin,
                       const battery::Hardware& hardware) {
    driver = {standby, charging, standbyPin, chargingPin, &hardware, 0};
    gauge = {};
    power = {};
    ready = false;
    pending = false;
    battery::initPower(power, hardware);
    myAssert(HAL_ADCEx_Calibration_Start(hardware.adc) == HAL_OK, "Battery calibration");
    // Allow seven RC time constants for the v0.7 divider on cold start.
    driver.nextSample = HAL_GetTick() + 350;
}

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef* adc) {
    if (adc == driver.hw->adc) ready = true;
}

// The boost supply and ADC are stable, but PA3 is still low and the bus
// is suspended. A missing DMA completion must never prevent rail recovery.
void battery::sampleBeforeLoad(const Hardware& hw) {
    ready = false;
    pending = false;
    const auto start = HAL_GetTick();
    if (HAL_ADC_Start_DMA(hw.adc, adcValues, 2) == HAL_OK) {
        while (!ready && HAL_GetTick() - start < 5) HAL_Delay(1);
    }
    const bool valid = ready;
    if (!valid) {
        HAL_ADC_Stop_DMA(hw.adc);
        softAssert(false, "Wake ADC");
    }
    gauge.wake(HAL_GetTick(), valid ? cellMv() : 0);
    ready = false;
}

void loopBattery(uint32_t ticks) {
    const auto& hw = *driver.hw;
    if (battery::servicePower(power, hw, ticks)) {
        ready = false;
        pending = false;
        driver.nextSample = HAL_GetTick();
        return;
    }
    observeCharger(ticks);
    if (ready) {
        ready = false;
        pending = false;
        // Compute outside the interrupt mask. Publish the snapshot together
        // so a FieldProtocol request cannot see a partially updated reading.
        auto next = gauge;
        next.sample(ticks, cellMv(), 3300 * adcValues[0] / 4096);
        microbus::detail::InterruptGuard guard;
        gauge = next;
    }
    if (int32_t(ticks - driver.nextSample) >= 0) {
        driver.nextSample = ticks + 40;
        if (pending) {
            HAL_ADC_Stop_DMA(hw.adc);
            ready = false;
            softAssert(false, "Battery ADC timeout");
        }
        pending = HAL_ADC_Start_DMA(hw.adc, adcValues, 2) == HAL_OK;
        myAssert(pending, "Battery ADC");
    }
}
#endif
