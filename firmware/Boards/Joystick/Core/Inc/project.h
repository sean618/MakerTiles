/* Copyright (c) 2024 Sean Bremner */
#ifndef PROJECT_H
#define PROJECT_H

#define BOARD_HANDLES_TIMER_CALLBACK

#include "stm32g030xx.h" // GPIO defs
#include "stm32g0xx_hal.h" // Get tick, delay
#include "stm32g0xx_hal_tim.h"
#ifdef __cplusplus
#include "FieldProtocol/fpCommon.hpp"
#endif
#include "Libraries/myAssert.h"

#define ENABLE_JOYSTICK_MODULE
#define ENABLE_BUTTONS_MODULE
#define NUM_BUTTONS 1

#define MAX_MICROBUS_TX_PACKETS 4 // Need 4 if we want max data rate from node to master
#define MAX_MICROBUS_RX_PACKETS 4

#endif