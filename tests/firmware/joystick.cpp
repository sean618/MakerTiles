#include "support/board.h"
ADC_HandleTypeDef hadc1;

int main() {
    tick = UINT32_MAX - 3;
    boardInit();
    hadc1.samples[0] = 10;
    hadc1.samples[1] = 30;
    boardLoop();
    assert(readField<uint16_t>("vertical") == 10);
    assert(readField<uint16_t>("horizontal") == 30);
    hadc1.samples[0] = 40;
    hadc1.failAt = 1;
    advanceTime(5);
    assert(readField<uint16_t>("vertical") == 10);
    hadc1.failAt = -1;
    advanceTime(5);
    assert(readField<uint16_t>("vertical") == 40);
}
