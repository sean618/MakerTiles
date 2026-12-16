#include "support/board.h"
#include "Libraries/ledStrip.h"

int main() {
    boardInit();
    uint16_t value = 0;
    expectRejected("serpentine_panel_width", 0, &value);
    expectRejected("num_leds", 0, &value);
    value = field("colours").span + 1;
    expectRejected("num_leds", 0, &value);
    --value;
    assert(setValues("num_leds", 0, &value));
    --value;
    assert(setValues("serpentine_panel_width", 0, &value));
    // The last, reversed row has just one pixel. It must map to itself.
    auto pixels = static_cast<uint8_t*>(field("colours").ptr);
    memset(pixels, 0, 3 * (value + 1));
    pixels[3 * value + 1] = 255;
    unsigned lit = 0;
    for (unsigned i = 0; i < 66; ++i) {
        ledStrip_TIM_PWM_PulseFinishedHalfCpltCallback();
        ledStrip_TIM_PWM_PulseFinishedCallback();
        for (unsigned j = 0; j < 384; ++j) lit += ledBuffer[j] == 58;
    }
    assert(lit > 0 && lit <= 8);
}
