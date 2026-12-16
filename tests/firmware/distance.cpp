#include "support/board.h"
#include "vl53lx_api.h"

int main() {
    tick = UINT32_MAX - 50;
    boardInit();
    advanceTime(100);
    advanceTime(10);
    assert(starts == 1);
    auto distances = static_cast<int16_t*>(field("distances").ptr);
    rangeReady = true;
    ranges = {3, {{0, 72}, {1, 99}, {0, 120}}};
    advanceTime(5);
    assert(readField<uint8_t>("num_objects") == 2 && distances[1] == 120);
    ranges.NumberOfObjectsFound = 0;
    advanceTime(5);
    assert(!readField<uint8_t>("num_objects") && !distances[1]);
    rangeReady = false;
    advanceTime(500);
    assert(HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_2) == GPIO_PIN_RESET);
    advanceTime(100);
    advanceTime(10);
    assert(starts == 2);
    rangeError = true;
    advanceTime(5);
    assert(HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_2) == GPIO_PIN_RESET);
}
