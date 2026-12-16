#include "support/board.h"
#include "Libraries/ledStrip.h"

int main() {
    boardInit();
    assert(field("colours").span == 49);
    for (unsigned i = 0; i < 6; ++i) {
        ledStrip_TIM_PWM_PulseFinishedHalfCpltCallback();
        ledStrip_TIM_PWM_PulseFinishedCallback();
    }
    assert(readField<uint16_t>("current") > 0);
    assert(!readField<uint32_t>("assert_count"));
}
