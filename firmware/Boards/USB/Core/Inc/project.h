
#ifndef PROJECT_H
#define PROJECT_H

#include "stm32f1xx.h" // GPIO defs
#include "stm32f1xx_hal.h" // Get tick, delay
#include "stm32f1xx_hal_tim.h"

#define USE_SPI_MASTER

// v0.10 PA9 controls the shared rail. Set to 1 only for a USB-only stack.
// No automatic source detection is wired to this MCU.
#ifndef USB_SUPPLIES_STACK
#define USB_SUPPLIES_STACK 0
#endif

#define MAX_USB_TX_PACKETS 10
#define MAX_USB_RX_PACKETS 10

// Leave two extra physical buffers for membership changes.
#define MAX_MICROBUS_TX_PACKETS 12
#define MICROBUS_TX_ENTRIES (MAX_MICROBUS_TX_PACKETS + 2)
#define MAX_MICROBUS_RX_PACKETS 5

 #define RETURN_CREDITS_BURST_SIZE MAX_MICROBUS_TX_PACKETS

#endif
