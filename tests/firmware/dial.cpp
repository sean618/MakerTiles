#include "support/board.h"
extern TIM_HandleTypeDef htim1, htim3;
extern "C" void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef*);

int main() {
    boardInit();
    HAL_TIM_PeriodElapsedCallback(&htim3);
    assert(!readField<int32_t>("position"));
    for (auto pin : {GPIO_PIN_11, GPIO_PIN_12, GPIO_PIN_11, GPIO_PIN_12}) {
        GPIOA->pins ^= pin;
        HAL_TIM_PeriodElapsedCallback(&htim3);
    }
    assert(std::abs(readField<int32_t>("position")) == 2);
    for (int i = 0; i < 10; ++i) HAL_TIM_PeriodElapsedCallback(&htim1);
    assert(readField<uint32_t>("pressed_count") == 1);
}
