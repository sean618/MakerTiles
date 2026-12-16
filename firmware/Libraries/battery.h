#pragma once
#ifndef BATTERY_FIELDS_ONLY
#include "project.h"
#endif

#if defined(ENABLE_BATTERY_MODULE) || defined(BATTERY_FIELDS_ONLY)
#include "FieldProtocol/fpCommon.hpp"
#include "batteryPower.h"

extern const fp::FieldTable batteryFieldTable;
extern const fp::FieldTable batteryGaugeFields;
#endif

#ifdef BATTERY_FIELDS_ONLY
namespace battery { extern Power power; }
#endif

#ifdef ENABLE_BATTERY_MODULE
namespace battery {
struct Hardware {
    RTC_HandleTypeDef* rtc;
    ADC_HandleTypeDef* adc;
    GPIO_TypeDef* enablePort;
    uint16_t enablePin;
    GPIO_TypeDef* wakePort;
    uint16_t wakePin;
    GPIO_TypeDef* boostPort;
    uint16_t boostPin;
    void (*restoreClock)();
};
void sampleBeforeLoad(const Hardware& hw);
void initPower(Power& power, const Hardware& hw);
bool servicePower(Power& power, const Hardware& hw, uint32_t now);
}

void initialiseBattery(
        GPIO_TypeDef * standbyGpio,
        uint16_t standbyPin,
        GPIO_TypeDef * chargeGpio,
        uint16_t chargePin,
        const battery::Hardware& hardware);
void loopBattery(uint32_t ticks);

#endif
