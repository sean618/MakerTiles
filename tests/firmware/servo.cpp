#include "support/board.h"
extern TIM_HandleTypeDef htim1, htim3;

int main() {
    boardInit();
    uint32_t angles[] = {0, 90, 180};
    assert(setValues("angles", 1, angles, 3));
    assert(htim3.compare[TIM_CHANNEL_1] == 544);
    assert(htim1.compare[TIM_CHANNEL_1] == 1522);
    assert(htim3.compare[TIM_CHANNEL_4] == 2500);
    angles[0] = 90;
    angles[2] = 181;
    expectRejected("angles", 1, angles, 3);
    assert(htim3.compare[TIM_CHANNEL_1] == 544);
    expectRejected("angles", 7, angles, 2);
    uint16_t endpoints[] = {600, 2500};
    expectRejected("min_pulses", 1, endpoints, 2);
    assert(static_cast<uint16_t*>(field("min_pulses").ptr)[1] == 544);
    assert(setValues("min_pulses", 1, endpoints));
    expectRejected("max_pulses", 1, endpoints);
}
