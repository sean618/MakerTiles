#include "support/board.h"
extern TIM_HandleTypeDef htim1;
extern "C" void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef*);

int main() {
    boardInit();
    // Active low. P22 and P21 sit at the ends of their respective banks.
    GPIOB->pins &= ~(GPIO_PIN_3 | GPIO_PIN_4);
    for (unsigned i = 0; i < 70000; ++i) HAL_TIM_PeriodElapsedCallback(&htim1);
    auto counts = static_cast<uint32_t*>(field("pressed_counts").ptr);
    for (unsigned i = 0; i < NUM_BUTTONS; ++i) assert(counts[i] == (i == 10 || i == 21));
}
