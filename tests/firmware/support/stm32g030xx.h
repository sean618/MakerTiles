#pragma once
#include <cstdint>
struct GPIO_TypeDef { uint16_t pins = 0xffff; };
inline GPIO_TypeDef portA, portB, portC;
inline auto GPIOA = &portA, GPIOB = &portB, GPIOC = &portC;
constexpr uint16_t GPIO_PIN_0 = 1, GPIO_PIN_1 = 2, GPIO_PIN_3 = 8,
                   GPIO_PIN_5 = 32, GPIO_PIN_6 = 64, GPIO_PIN_7 = 128,
                   GPIO_PIN_15 = 0x8000;
