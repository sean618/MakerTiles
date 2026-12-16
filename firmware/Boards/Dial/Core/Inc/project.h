
#ifndef PROJECT_H
#define PROJECT_H

#define BOARD_HANDLES_PS_EXTI
#define BOARD_HANDLES_TIMER_CALLBACK

#include "stm32c011xx.h" // GPIO defs
#include "stm32c0xx_hal.h" // Get tick, delay
#include "stm32c0xx_hal_tim.h"
#ifdef __cplusplus
#include "FieldProtocol/fpCommon.hpp"
#endif
#include "Libraries/myAssert.h"

#define ENABLE_ROTARY_ENCODER_MODULE
#define ENABLE_BUTTONS_MODULE

#define NUM_BUTTONS 1

#define BUTTON_FIELDS_OFFSET NUM_ROTARY_ENCODER_FIELDS


#define MAX_MICROBUS_TX_PACKETS 4 // Need 4 if we want max data rate from node to master
#define MAX_MICROBUS_RX_PACKETS 4

#endif
