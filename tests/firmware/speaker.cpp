#include "support/board.h"
extern I2S_HandleTypeDef hi2s1;
void HAL_I2S_TxHalfCpltCallback(I2S_HandleTypeDef*);
void HAL_I2S_TxCpltCallback(I2S_HandleTypeDef*);

int main() {
    boardInit();
    for (unsigned i = 0; i <= 255; ++i) {
        uint8_t divider = i;
        const auto previous = readField<uint8_t>("frequency_16k_divider");
        if (i && 40 % i == 0) {
            assert(setValues("frequency_16k_divider", 0, &divider));
            assert(readField<uint8_t>("frequency_16k_divider") == i);
        } else {
            expectRejected("frequency_16k_divider", 0, &divider);
            assert(readField<uint8_t>("frequency_16k_divider") == previous);
        }
    }
    uint8_t divider = 2;
    assert(setValues("frequency_16k_divider", 0, &divider));
    uint8_t samples[160];
    memset(samples, 1, sizeof(samples));
    assert(setValues("buffer", 0, samples, 160));
    HAL_I2S_TxHalfCpltCallback(&hi2s1);
    assert(audioBuffer[39] && !audioBuffer[40]);
    HAL_I2S_TxCpltCallback(&hi2s1);
    assert(audioBuffer[40] && audioBuffer[79]);
    while (setValues("buffer", 0, samples, 160)) {}
    assert(readField<uint64_t>("overflows") == 160);
    writeField<uint8_t>("run", 0);
    expectRejected("buffer", 0, samples, 160);
}
