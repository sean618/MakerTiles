#pragma once
#include "stm32g030xx.h"
#include "stm32g0xx_hal_tim.h"

enum HAL_StatusTypeDef { HAL_OK, HAL_ERROR };
struct DMA_HandleTypeDef { bool busy = false; };
struct SPI_HandleTypeDef { DMA_HandleTypeDef* hdmatx = nullptr; };
struct I2C_HandleTypeDef {};
inline uint32_t tick;
inline uint32_t HAL_GetTick() { return tick; }
inline void HAL_Delay(uint32_t ms) { tick += ms; }

HAL_StatusTypeDef HAL_I2C_Master_Transmit(I2C_HandleTypeDef*, uint16_t, uint8_t*, uint16_t, uint32_t);
HAL_StatusTypeDef HAL_I2C_Master_Receive(I2C_HandleTypeDef*, uint16_t, uint8_t*, uint16_t, uint32_t);

enum GPIO_PinState { GPIO_PIN_RESET, GPIO_PIN_SET };
inline GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef* port, uint16_t pin) {
    return (port->pins & pin) ? GPIO_PIN_SET : GPIO_PIN_RESET;
}
inline void HAL_GPIO_WritePin(GPIO_TypeDef* port, uint16_t pin, GPIO_PinState state) {
    if (state == GPIO_PIN_SET) port->pins |= pin;
    else port->pins &= ~pin;
}

inline HAL_StatusTypeDef HAL_TIM_Base_Start_IT(TIM_HandleTypeDef*) { return HAL_OK; }
inline HAL_StatusTypeDef HAL_TIM_PWM_Start(TIM_HandleTypeDef*, unsigned) { return HAL_OK; }
inline uint8_t* ledBuffer;
inline HAL_StatusTypeDef HAL_TIM_PWM_Start_DMA(TIM_HandleTypeDef*, unsigned, uint32_t* p, unsigned) {
    ledBuffer = reinterpret_cast<uint8_t*>(p);
    return HAL_OK;
}
struct I2S_HandleTypeDef {};
inline uint16_t* audioBuffer;
inline HAL_StatusTypeDef HAL_I2S_DMAStop(I2S_HandleTypeDef*) { return HAL_OK; }
inline HAL_StatusTypeDef HAL_I2S_Transmit_DMA(I2S_HandleTypeDef*, uint16_t* p, unsigned) {
    audioBuffer = p;
    return HAL_OK;
}

#ifdef TEST_LIGHTSOUND
struct ADC_HandleTypeDef {};
inline HAL_StatusTypeDef HAL_ADC_Start_DMA(ADC_HandleTypeDef*, uint32_t*, unsigned) { return HAL_OK; }
#endif
#if defined(TEST_LIGHTSOUND) || defined(TEST_IMU)
constexpr unsigned I2C_MEMADD_SIZE_8BIT = 1;
HAL_StatusTypeDef HAL_I2C_Mem_Read(I2C_HandleTypeDef*, unsigned, unsigned, unsigned, uint8_t*, unsigned, unsigned);
HAL_StatusTypeDef HAL_I2C_Mem_Write(I2C_HandleTypeDef*, unsigned, unsigned, unsigned, uint8_t*, unsigned, unsigned);
#endif
#ifdef TEST_SCREEN
#include "screenHal.h"
#endif
#ifdef TEST_BATTERY
#include "powerHal.h"
#endif
#ifdef TEST_JOYSTICK
struct ADC_HandleTypeDef { unsigned index = 0; int failAt = -1; uint16_t samples[2]{}; };
inline HAL_StatusTypeDef HAL_ADC_Start(ADC_HandleTypeDef* adc) { adc->index = 0; return HAL_OK; }
inline HAL_StatusTypeDef HAL_ADC_Stop(ADC_HandleTypeDef*) { return HAL_OK; }
inline unsigned HAL_ADC_GetValue(ADC_HandleTypeDef* adc) { return adc->samples[adc->index++]; }
inline HAL_StatusTypeDef HAL_ADC_PollForConversion(ADC_HandleTypeDef* adc, unsigned) {
    return int(adc->index) == adc->failAt ? HAL_ERROR : HAL_OK;
}
#endif
