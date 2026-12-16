#include "board.h"
#include <cmath>

extern I2C_HandleTypeDef hi2c1;

struct Bus {
    uint8_t reg = 0;
    unsigned writes = 0, setups = 0;
    bool correctId = true, ready = true;

    bool write(uint8_t* bytes, uint16_t size) {
        ++writes;
        reg = bytes[0];
        if (reg == 2) {
            assert(size == 3 && bytes[1] == 0x10 && bytes[2] == 0);
            ++setups;
        } else {
            assert(size == 1 && (reg == 0 || reg == 0xfe || reg == 0xff));
        }
        return true;
    }

    bool read(uint8_t* bytes, uint16_t size) {
        if (reg == 0) {
            assert(size == 4 && setups);
            if (!ready) return false;
            const uint8_t sample[] = {0x20, 0, 0x80, 0};
            std::memcpy(bytes, sample, size);
        } else {
            assert(size == 2);
            bytes[0] = reg == 0xfe ? 0x54 : 0x10;
            bytes[1] = reg == 0xfe ? 0x49 : correctId ? 0x50 : 0;
        }
        return true;
    }
};

static Bus bus;

HAL_StatusTypeDef HAL_I2C_Master_Transmit(I2C_HandleTypeDef* i2c, uint16_t address,
                                          uint8_t* data, uint16_t size, uint32_t timeout) {
    assert(i2c == &hi2c1 && address == 0x80 && timeout == 5);
    return bus.write(data, size) ? HAL_OK : HAL_ERROR;
}

HAL_StatusTypeDef HAL_I2C_Master_Receive(I2C_HandleTypeDef* i2c, uint16_t address,
                                         uint8_t* data, uint16_t size, uint32_t timeout) {
    assert(i2c == &hi2c1 && address == 0x80 && timeout == 5);
    return bus.read(data, size) ? HAL_OK : HAL_ERROR;
}

int main() {
    tick = 0xffffffe0u;
    boardInit();
    assert(std::isnan(readField<float>("temperature")));
    advanceTime(19);
    assert(bus.writes == 0);
    advanceTime(1);
    assert(bus.writes == 4);
    advanceTime(19);
    assert(readField<uint32_t>("sample_count") == 0);
    advanceTime(1);
    assert(readField<float>("temperature") == -19.375f);
    assert(readField<float>("humidity") == 50);
    assert(readField<uint32_t>("sample_count") == 1);
    advanceTime(979);
    assert(bus.writes == 4);
    advanceTime(1);
    assert(bus.writes == 5);
    bus.ready = false;
    advanceTime(20);
    assert(std::isnan(readField<float>("temperature")));
    assert(std::isnan(readField<float>("humidity")));
    assert(readField<uint32_t>("sensor_errors") == 1);
    advanceTime(999);
    assert(bus.writes == 5);
    bus.ready = true;
    bus.correctId = false;
    advanceTime(1);
    assert(readField<uint32_t>("sensor_errors") == 2 && bus.setups == 1);
    bus.correctId = true;
    advanceTime(1000);
    advanceTime(20);
    assert(bus.setups == 2 && readField<uint32_t>("sample_count") == 2);
    assert(readField<float>("temperature") == -19.375f);
    assert(readField<uint32_t>("assert_count") == 0);
}
