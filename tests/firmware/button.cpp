#include "support/board.h"
extern TIM_HandleTypeDef htim1;
extern "C" void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef*);

static void sample(GPIO_PinState state, unsigned ms) {
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_11, state);
    while (ms--) HAL_TIM_PeriodElapsedCallback(&htim1);
}

int main() {
    boardInit();
    sample(GPIO_PIN_SET, 9);
    assert(!readField<uint8_t>("pressed"));
    sample(GPIO_PIN_RESET, 1);
    sample(GPIO_PIN_SET, 70000);
    assert(readField<uint32_t>("pressed_count") == 1);
    sample(GPIO_PIN_RESET, 9);
    sample(GPIO_PIN_SET, 10);
    assert(readField<uint32_t>("pressed_count") == 1);
    sample(GPIO_PIN_RESET, 10);
    assert(!readField<uint8_t>("pressed"));
    sample(GPIO_PIN_SET, 10);
    assert(readField<uint32_t>("pressed_count") == 2);
}
