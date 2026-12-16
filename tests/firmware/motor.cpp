#include "support/board.h"

int main() {
    tick = UINT32_MAX - 200;
    boardInit();
    auto powers = static_cast<int32_t*>(field("powers").ptr);
    assert(!powers[0] && !powers[1]);
    int32_t values[] = {20, -101};
    expectRejected("powers", 0, values, 2);
    assert(!powers[0]);
    values[1] = -100;
    assert(setValues("powers", 0, values, 2));
    advanceTime(500);
    assert(setValues("powers", 0, values, 1));
    advanceTime(500);
    assert(powers[0] == 20 && !powers[1]);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_RESET);
    advanceTime(2);
    assert(!powers[0]);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_SET);
    advanceTime(2);
    assert(!powers[0]);
}
