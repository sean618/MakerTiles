#include "support/board.h"
extern TIM_HandleTypeDef htim1;
extern "C" void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef*);

int main() {
    GPIOA->pins = GPIOB->pins = 0;
    boardInit();
    auto counts = static_cast<uint32_t*>(field("pressed_counts").ptr);
    GPIOB->pins = GPIO_PIN_0;
    for (unsigned i = 0; i < 70000; ++i) HAL_TIM_PeriodElapsedCallback(&htim1);
    for (unsigned i = 0; i < NUM_BUTTONS; ++i) assert(counts[i] == (i == 2));
}
