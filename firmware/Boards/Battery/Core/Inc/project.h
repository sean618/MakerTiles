
#ifndef PROJECT_H
#define PROJECT_H

#define BOARD_HANDLES_PS_EXTI
#define BOARD_HANDLES_TIMER_CALLBACK
#define FP_HOST_ASSERT 0

#include "stm32g030xx.h" // GPIO defs
#include "stm32g0xx_hal.h" // Get tick, delay
#include "stm32g0xx_hal_tim.h"
#ifdef __cplusplus
#include "FieldProtocol/fpCommon.hpp"
#endif
#include "Libraries/myAssert.h"

#define ENABLE_BATTERY_MODULE

#define MAX_MICROBUS_TX_PACKETS 4
#define MAX_MICROBUS_RX_PACKETS 4

#endif