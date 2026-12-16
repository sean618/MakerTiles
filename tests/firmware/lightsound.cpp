#include "support/board.h"
ADC_HandleTypeDef hadc1;
static unsigned gainCode;
static bool missing;

HAL_StatusTypeDef HAL_I2C_Mem_Write(I2C_HandleTypeDef*, unsigned address, unsigned reg,
                                     unsigned, uint8_t* value, unsigned, unsigned) {
    assert(address == 0xa6);
    if (reg == 5) gainCode = *value;
    return HAL_OK;
}
HAL_StatusTypeDef HAL_I2C_Mem_Read(I2C_HandleTypeDef*, unsigned, unsigned reg,
                                    unsigned, uint8_t* data, unsigned length, unsigned) {
    if (missing) return HAL_ERROR;
    memset(data, 0, length);
    if (reg == 6) *data = 0xc2;
    else if (reg == 7) *data = 8;
    else { assert(reg == 10 && length == 12); data[6] = 42; }
    return HAL_OK;
}

int main() {
    boardInit();
    boardLoop();
    assert(gainCode == 1);
    uint16_t gain = 18;
    assert(setValues("gain", 0, &gain));
    assert(gainCode == 1);
    advanceTime(100);
    assert(gainCode == 4);
    gain = 2;
    expectRejected("gain", 0, &gain);
    auto red = static_cast<uint32_t*>(field("red").ptr);
    advanceTime(100);
    assert(*red == 42);
    missing = true;
    advanceTime(100);
    assert(*red == 0xffffff);
    missing = false;
    advanceTime(1000);
    advanceTime(100);
    assert(*red == 42);
}
