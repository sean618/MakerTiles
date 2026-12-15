#pragma once
#include "battery/power.hpp"

namespace battery {
struct Hardware {
    RTC_HandleTypeDef* rtc;
    ADC_HandleTypeDef* adc;
    GPIO_TypeDef* enablePort;
    uint16_t enablePin;
    GPIO_TypeDef* wakePort;
    uint16_t wakePin;
    void (*restoreClock)();
};
void initPower(Power& power, const Hardware& hw);
bool servicePower(Power& power, const Hardware& hw, uint32_t now);
}
