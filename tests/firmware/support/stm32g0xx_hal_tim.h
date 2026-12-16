#pragma once
struct TIM_HandleTypeDef { unsigned compare[4]{}; };
enum { TIM_CHANNEL_1, TIM_CHANNEL_2, TIM_CHANNEL_3, TIM_CHANNEL_4 };
inline unsigned __HAL_TIM_GET_AUTORELOAD(TIM_HandleTypeDef*) { return 20000; }
inline void __HAL_TIM_SET_COMPARE(TIM_HandleTypeDef* timer, unsigned channel, unsigned value) {
    timer->compare[channel] = value;
}
