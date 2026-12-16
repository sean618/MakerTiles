/* Copyright (c) 2024 Sean Bremner */
#include "joystick.h"
#ifdef ENABLE_JOYSTICK_MODULE

#include "microbus/src/util.hpp"
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <stdint.h>

typedef struct sJoystickDriver {
    uint16_t horizontal;
    uint16_t lastHorizontal;
    uint16_t vertical;
    uint16_t lastVertical;
    ADC_HandleTypeDef * adc;
} JoystickDriver;

static JoystickDriver joystick = {};

const fp::FieldEntry joystickFields[] = {
    { &joystick.horizontal,   "horizontal",   1,  fp::FieldDataType::Uint,   2,  fp::FieldFlags::Gettable,  NULL, NULL, "counts"},
    { &joystick.vertical,     "vertical",     1,  fp::FieldDataType::Uint,   2,  fp::FieldFlags::Gettable,  NULL, NULL, "counts"},
};

const fp::FieldTable joystickFieldTable = {
    .fields = (fp::FieldEntry*) joystickFields,
    .numFields = sizeof(joystickFields)/sizeof(fp::FieldEntry)
};

// ======================== //

void initialiseJoystick(ADC_HandleTypeDef * adc) {
    joystick.adc = adc;    
}

void loopJoystick(uint32_t ticks) {
    static uint32_t nextTicks = ticks;

    
    if (int32_t(ticks - nextTicks) >= 0) {
        nextTicks = ticks + 5;
        uint32_t adcVal[2];
        if (HAL_ADC_Start(joystick.adc) != HAL_OK) {
            softAssert(false, "Joystick ADC start failed");
            return;
        }
        for (unsigned i = 0; i < 2; ++i) {
            if (HAL_ADC_PollForConversion(joystick.adc, 5) != HAL_OK) {
                HAL_ADC_Stop(joystick.adc);
                softAssert(false, "Joystick ADC conversion failed");
                return;
            }
            adcVal[i] = HAL_ADC_GetValue(joystick.adc);
        }
        HAL_ADC_Stop(joystick.adc);
        microbus::detail::InterruptGuard guard;
        joystick.vertical = adcVal[0];
        joystick.horizontal = adcVal[1];
    }
}

#endif //ENABLE_JOYSTICK_MODULE
