#include "support/board.h"
#include <cmath>
static uint8_t registers[256] = {0xa0};
static bool missing;

HAL_StatusTypeDef HAL_I2C_Mem_Write(I2C_HandleTypeDef*, unsigned, unsigned reg, unsigned,
                                     uint8_t* data, unsigned size, unsigned) {
    memcpy(registers + reg, data, size);
    return HAL_OK;
}
HAL_StatusTypeDef HAL_I2C_Mem_Read(I2C_HandleTypeDef*, unsigned, unsigned reg, unsigned,
                                    uint8_t* data, unsigned size, unsigned) {
    if (missing) return HAL_ERROR;
    memcpy(data, registers + reg, size);
    return HAL_OK;
}
int main() {
    GPIOA->pins &= ~GPIO_PIN_12;
    boardInit();
    assert(tick == 0 && std::isnan(readField<float>("pitch")));
    advanceTime(1000);
    advanceTime(1000);
    advanceTime(100);
    assert(readField<float>("pitch") == 0);
    missing = true;
    advanceTime(100);
    assert(std::isnan(readField<float>("pitch")));
    assert(!(GPIOA->pins & GPIO_PIN_0));
}
