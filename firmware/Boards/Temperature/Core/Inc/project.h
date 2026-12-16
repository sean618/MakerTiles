
#ifndef PROJECT_H
#define PROJECT_H

#define BOARD_HANDLES_PS_EXTI
#define BOARD_HANDLES_TIMER_CALLBACK

#include "stm32g030xx.h" // GPIO defs
#include "stm32g0xx_hal.h" // Get tick, delay
#include "stm32g0xx_hal_tim.h"
#ifdef __cplusplus
#include "FieldProtocol/fpCommon.hpp"
#endif
#include "Libraries/myAssert.h"

#ifdef TEMP_V01
#define ENABLE_TEMPERATURE_MODULE // TMP102
#else
#define ENABLE_HDC1080_MODULE // v0.5
#endif

#define MAX_MICROBUS_TX_PACKETS 4 // Need 4 if we want max data rate from node to master
#define MAX_MICROBUS_RX_PACKETS 4


#endif