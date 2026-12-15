#include "project.h"
#include "Libraries/wireless.h"
#include "stm32/stm32Wireless.h"

extern SPI_HandleTypeDef hspi1, hspi2;
extern TIM_HandleTypeDef htim3;
extern RTC_HandleTypeDef hrtc;
extern "C" void SystemClock_Config();

// Wireless v0.5. SPI1 is shared with the local tiles, SPI2 is dedicated to U4.
static const WirelessBusConfig bus = {
    &hspi1, &htim3, &hrtc, GPIOA, GPIO_PIN_1, GPIOA, GPIO_PIN_6,
    GPIO_PIN_5 | GPIO_PIN_7, SystemClock_Config
};
static const Nrf24Config radio = {
    &hspi2,
    GPIOA, GPIO_PIN_11, // CE
    GPIOC, GPIO_PIN_14, // CSN
    GPIOA, GPIO_PIN_2,  // active-low IRQ
    42, {0x4d, 0x54, 0xb6, 0x32, 0xac}
};

extern "C" void boardInit() {
    // Preserve UIDs assigned by the original wireless firmware.
    const uint64_t uid = (uint64_t(HAL_GetUIDw0() ^ HAL_GetUIDw2()) << 32) | HAL_GetUIDw1();
    initWireless(bus, radio, uid, &assertFieldTable);
}

extern "C" void boardLoop() {
    loopWireless();
}

extern "C" void HAL_GPIO_EXTI_Rising_Callback(uint16_t pin) {
    wirelessPacketStart(pin);
}
