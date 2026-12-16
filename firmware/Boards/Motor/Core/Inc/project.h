
#ifndef PROJECT_H
#define PROJECT_H

#define BOARD_HANDLES_PS_EXTI

#include "stm32g030xx.h" // GPIO defs
#include "stm32g0xx_hal.h" // Get tick, delay
#include "stm32g0xx_hal_tim.h"
#ifdef __cplusplus
#include "FieldProtocol/fpCommon.hpp"
#endif
#include "Libraries/myAssert.h"

#define ENABLE_DCMOTOR_MODULE
#define MOTOR_COMMAND_TIMEOUT_MS 1000U

#define NUM_DCMOTORS 2

#define MAX_MICROBUS_TX_PACKETS 4 // Need 4 if we want max data rate from node to master
#define MAX_MICROBUS_RX_PACKETS 4

#endif