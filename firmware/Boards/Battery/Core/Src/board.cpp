
#include "string.h"
#include "stdbool.h"
#include "stdint.h"
#include "stdio.h"
#include "stdlib.h"

#include "project.h"
#include "stm32g0xx_hal.h"
#include "stm32/stm32Node.h"
#include "Libraries/battery.h"

extern SPI_HandleTypeDef hspi1;
extern TIM_HandleTypeDef htim3;
extern ADC_HandleTypeDef hadc1;

extern RTC_HandleTypeDef hrtc;
extern "C" void SystemClock_Config();

// PA3 switches both outputs. PA0 senses Interrupt5V. On v0.7 PC15
// pulls U5 EN low in sleep. It is unconnected on v0.6 and v0.10.
static const battery::Hardware hardware = {
    &hrtc, &hadc1, GPIOA, GPIO_PIN_3, GPIOA, GPIO_PIN_0,
    GPIOC, GPIO_PIN_15, SystemClock_Config
};

const fp::FieldTable * fieldTables[] = {
    &batteryFieldTable,
    &assertFieldTable,
    &batteryGaugeFields
};
fp::BoardInfo boardInfo = {
    .boardName = "battery",
    .customName = "battery",
    .uniqueId = 0,
    .numFields = 0
};

extern "C" void boardInit() {
    initialiseBattery(
        GPIOB,
        GPIO_PIN_0,
        GPIOB,
        GPIO_PIN_3,
        hardware
    );
	protocolInit(fieldTables, sizeof(fieldTables)/sizeof(fp::FieldTable *), &boardInfo, &hspi1, 1, GPIOA, GPIO_PIN_6, &htim3, GPIO_PIN_1);
}

extern "C" void boardLoop() {    
   loopBattery(HAL_GetTick());
}

// Override the HAL defaults explicitly. The generic node hooks are weak too.
extern "C" void HAL_GPIO_EXTI_Rising_Callback(uint16_t pin) {
    if (pin == GPIO_PIN_1) protocol_GPIO_EXTI_Rising_Callback();
}

extern "C" void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef* timer) {
    if (timer == &htim3) protocol_TIM_PeriodElapsedCallback();
}
