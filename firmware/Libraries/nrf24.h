#pragma once

#include "project.h"
#include <stdbool.h>
#ifdef ENABLE_WIRELESS_MODULE

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    SPI_HandleTypeDef* spi;
    GPIO_TypeDef* enablePort;
    uint16_t enablePin;
    GPIO_TypeDef* selectPort;
    uint16_t selectPin;
    GPIO_TypeDef* irqPort;
    uint16_t irqPin;
    uint16_t rateKbps;
    uint8_t channel;
    uint8_t address[5];
} Nrf24Config;

typedef enum { NRF_IDLE, NRF_RECEIVED, NRF_SENT, NRF_FAILURE } Nrf24Event;

bool initNrf24(const Nrf24Config* config);
bool nrf24Listen(void);
bool nrf24Transmit(const uint8_t payload[32]);
bool nrf24TxSpace(bool* available, bool* empty);
bool nrf24Append(const uint8_t payload[32]);
Nrf24Event pollNrf24(uint8_t payload[32]);

#ifdef __cplusplus
}
#endif
#endif
