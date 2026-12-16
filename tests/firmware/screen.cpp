#include "support/board.h"
extern SPI_HandleTypeDef hspi2;

int main() {
    hspi2.hdmatx = &displayDma;
    boardInit();
    transfers = 0;
    tick = UINT32_MAX - 30;
    writeField<uint16_t>("rectangle_width", 8);
    writeField<uint16_t>("rectangle_height", 3);
    uint8_t draw = 1;
    stall = true;
    assert(setValues("rectangle_draw", 0, &draw));
    boardLoop();
    assert(aborts == 1 && transfers == 1);
    stall = false;
    assert(setValues("rectangle_draw", 0, &draw));
    boardLoop();
    assert(aborts == 1 && transfers == 4);
}
