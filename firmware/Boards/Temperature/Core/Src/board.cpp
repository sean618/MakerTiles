
#include "string.h"
#include "stdbool.h"
#include "stdint.h"
#include "stdio.h"
#include "stdlib.h"

#include "stm32g0xx_hal.h"

#include "project.h"
#include "Libraries/temperatureSensor.h"
#include "stm32/stm32Node.h"

extern SPI_HandleTypeDef hspi1;
extern TIM_HandleTypeDef htim3;

extern I2C_HandleTypeDef hi2c1;

const fp::FieldTable * fieldTables[] = {
    &temperatureSensorFieldTable,
    &assertFieldTable
};
fp::BoardInfo boardInfo = {
    .boardName = "temperatureSensor",
    .customName = "temperatureSensor",
    .uniqueId = 0,
    .numFields = 0
};


extern "C" void boardInit() {
    initTemperatureSensor(&hi2c1);
    protocolInit(fieldTables, sizeof(fieldTables)/sizeof(fp::FieldTable *), &boardInfo, &hspi1, 1, GPIOA, GPIO_PIN_6, &htim3, GPIO_PIN_1);
}

extern "C" void boardLoop() {    
   loopTemperatureSensor(HAL_GetTick());
}

// Select the node callbacks explicitly over the weak Cube HAL defaults.
extern "C" void HAL_GPIO_EXTI_Rising_Callback(uint16_t pin) {
    if (pin == GPIO_PIN_1) protocol_GPIO_EXTI_Rising_Callback();
}

extern "C" void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef* timer) {
    if (timer == &htim3) protocol_TIM_PeriodElapsedCallback();
}
