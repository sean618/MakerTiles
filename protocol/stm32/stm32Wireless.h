#pragma once
#include "project.h"
#ifdef ENABLE_WIRELESS_MODULE
#include "Libraries/wireless.h"

struct WirelessBusConfig {
    SPI_HandleTypeDef* spi;
    TIM_HandleTypeDef* timer;
    RTC_HandleTypeDef* rtc;
    GPIO_TypeDef* psPort;
    uint16_t psPin;
    GPIO_TypeDef* misoPort;
    uint16_t misoPin;
    uint16_t clockAndMosiPins; // on the same port as MISO
    void (*restoreClock)();
};

namespace wirelessBus {
using microbus::wireless::Board;
using microbus::wireless::Role;

struct Events {
    bool externalStart;
    bool validMaster;
};
void init(const WirelessBusConfig& config);
void packetStart(uint16_t pin);
Events takeEvents();
void suspend();
void resume(Board& board);
void serviceController(Board& board);
void localSlot(Board& board, uint32_t nowUs);
uint32_t micros();
bool sleep(uint32_t seconds, const WirelessBusConfig& config);
} // namespace wirelessBus
#endif
