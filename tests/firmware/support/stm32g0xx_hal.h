#pragma once
#include "stm32g030xx.h"
#include "stm32g0xx_hal_tim.h"

enum HAL_StatusTypeDef { HAL_OK, HAL_ERROR };
struct SPI_HandleTypeDef {};
struct I2C_HandleTypeDef {};
inline uint32_t tick;
inline uint32_t HAL_GetTick() { return tick; }
inline void HAL_Delay(uint32_t ms) { tick += ms; }

HAL_StatusTypeDef HAL_I2C_Master_Transmit(I2C_HandleTypeDef*, uint16_t, uint8_t*, uint16_t, uint32_t);
HAL_StatusTypeDef HAL_I2C_Master_Receive(I2C_HandleTypeDef*, uint16_t, uint8_t*, uint16_t, uint32_t);

#ifdef TEST_BATTERY
#include "powerHal.h"
#endif
