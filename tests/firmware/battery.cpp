#include "board.h"
#include "Libraries/battery.h"
#include "Libraries/batteryGauge.h"
#include <cassert>

static void checkPowerPolicy() {
    battery::Power power;
    power.begin(UINT32_MAX - 100);
    power.requested = 60;
    assert(!power.poll(UINT32_MAX - 100));
    assert(!power.poll(148));
    assert(power.poll(149) == 60);
    power.resume(150, battery::Power::Button);
    assert(!power.requested && power.wakes == 1 && power.lastAwakeMs == 250);
    power.requested = 5;
    assert(!power.poll(200));
    power.requested = 0;
    assert(!power.poll(500));
    power.untilButton = true;
    assert(!power.poll(600));
    assert(!power.poll(850, true));
    assert(power.poll(2600, true) == battery::Power::buttonOnly);
    power.resume(2601, battery::Power::Button);
    assert(!power.untilButton && !power.poll(3000));
    power.fallback = 600;
    power.awakeSeconds = 10;
    const auto record = battery::Power::record(power.settings());
    power = {};
    power.restoreRecord(record);
    power.restoreRecord(record ^ 1);
    power.begin(0);
    assert(!power.poll(9999) && !power.poll(10000));
    assert(power.poll(10250) == 600);
    power.resume(10251, battery::Power::Timer);
    assert(power.wakes == 1 && !power.poll(10252));
    assert(!power.poll(20251) && power.poll(20501) == 600);
    power.resume(20502, battery::Power::Failure);
    assert(power.wakes == 1 && !power.poll(20503));
}


ADC_HandleTypeDef hadc1;
RTC_HandleTypeDef hrtc;
volatile uint64_t _batterySettings[FLASH_PAGE_SIZE/8];
unsigned clocks, stops;
bool press;
extern "C" void SystemClock_Config() { ++clocks; }

void HAL_PWR_EnterSTOPMode(int, int) {
    assert(suspended && tickStopped && !hadc1.powered);
    assert(!HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_3));
    assert(!HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_15));
    assert(enabled[EXTI0_1_IRQn] && EXTI->IMR1 == GPIO_PIN_0);
    assert(!EXTI->sharedPending);
    assert(enabled[RTC_TAMP_IRQn] == (hrtc.seconds != 0));
    ++stops;
    if (press) {
        // Released before the CPU samples PA0. Only EXTI can catch this.
        pulseLow(GPIOA, GPIO_PIN_0);
        assert(EXTI->sharedPending);
    } else {
        assert(enabled[RTC_TAMP_IRQn] && hrtc.seconds == 54);
        hrtc.expired = true;
    }
}

static void checkGauge() {
    using battery::percent;
    assert(percent(3300, false) == 0 && percent(3400, false) == 5);
    assert(percent(3750, false) == 40 && percent(3800, false) == 50);
    assert(percent(4150, false) == 95 && percent(4200, false) == 100);
    assert(percent(4200, true) == 95);
    for (bool charging : {false, true}) {
        for (unsigned v = 2500; v < 4500; ++v) {
            const auto delta = percent(v + 1, charging) - percent(v, charging);
            assert(delta <= 1 && percent(v, charging) <= 100);
        }
    }

    battery::Gauge g;
    g.observePins(0, false, false);
    g.sample(0, 120, 0);
    assert(!g.present && !g.level);
    g.sample(40, 3200, 20);
    assert(g.present && !g.level);
    g.wake(0, 0);
    g.observePins(0, true, false);
    g.sample(100, 4200, 100);
    assert(!g.present);
    g.sample(2300, 4200, 100);
    assert(g.charging && !g.charged && g.level == 95);
    g.observePins(2400, false, true);
    g.sample(2400, 4200, 100);
    assert(!g.charged && g.level == 95);
    g.sample(4700, 4200, 100);
    assert(g.charged && g.level == 100);
    g.observePins(4800, true, false);
    g.observePins(4810, false, true);
    g.sample(4830, 4200, 100);
    assert(!g.present && !g.charged && !g.level);
    g.observePins(7500, false, true);
    g.sample(7500, 4200, 100);
    assert(g.charged);
    g.sample(7600, 0, 0);
    assert(!g.present && !g.charged && !g.mv);

    g.wake(UINT32_MAX - 100, 3900);
    g.observePins(0, false, false);
    g.sample(300, 3800, 200);
    assert(g.correctionMv == 100 && g.level == 70);
    g.sample(340, 3840, 200);
    assert(g.mv == 3805 && g.level == 70);
    for (int i = 0; i < 40; ++i) g.sample(380 + i * 40, 3850, 100);
    assert(g.correctionMv == 50 && g.level == 70);
    g.observePins(2200, true, false);
    g.sample(2200, 3850, 200);
    assert(!g.correctionMv);
    g.wake(0, 4100);
    g.observePins(0, false, false);
    g.sample(400, 3700, 200);
    assert(!g.correctionMv);
    g.wake(0, 3800);
    g.observePins(0, false, false);
    g.sample(400, 3700, 200);
    g.sample(15000, 3700, 200);
    assert(!g.correctionMv && g.level == 30);
}

int main() {
    checkGauge();
    checkPowerPolicy();
    for (auto& record : _batterySettings) record = UINT64_MAX;
    boardInit();
    assert(HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_3));
    advanceTime(349);
    assert(!hadc1.buffer);
    advanceTime(1);
    assert(hadc1.buffer);
    advanceTime(40);
    assert(readField<uint32_t>("voltagemv") == 3867);
    assert(readField<uint32_t>("currentma") == 206);
    assert(readField<uint32_t>("level") == 63);

    writeField("awake_timeout_seconds", 6u);
    writeField("default_sleep_seconds", 54u);
    advanceTime(0);
    assert(writes == 1 && !unlocked);
    // Simulate reboot with an interrupted flash write after the valid record.
    _batterySettings[1] = 0;
    writeField("default_sleep_seconds", 0u);
    boardInit();
    assert(readField<uint32_t>("default_sleep_seconds") == 54);
    for (unsigned n = 1; n <= 2; ++n) {
        advanceTime(6000);
        advanceTime(249);
        assert(stops == n - 1);
        advanceTime(1);
        assert(hadc1.wakeSamples == n && readField<uint32_t>("wake_mv") == 3947);
        assert(stops == n && clocks == n && resumes == n);
        assert(hadc1.powered && !tickStopped && !hrtc.seconds);
        assert(HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_3) && HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_15));
        assert(readField<uint32_t>("wake_count") == n);
        assert(readField<uint32_t>("wake_reason") == battery::Power::Timer);
        assert(readField<uint32_t>("last_awake_ms") == 6250);
    }
    assert(writes == 1 && readField<uint32_t>("assert_count") == 0);
    advanceTime(0);
    assert(hadc1.buffer);
    press = true;
    writeField("sleep_until_button", true);
    advanceTime(0);
    advanceTime(250);
    assert(readField<uint32_t>("wake_reason") == battery::Power::Button);
    assert(!readField<bool>("sleep_until_button"));

    hadc1.missWakeSample = true;
    writeField("sleep_until_button", true);
    advanceTime(0);
    advanceTime(250);
    assert(readField<uint32_t>("wake_mv") == 0 && !suspended);
    assert(HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_3));
    assert(readField<uint32_t>("assert_count") == 1);

    hrtc.fail = true;
    writeField("sleep_seconds", 10u);
    advanceTime(0);
    advanceTime(250);
    assert(readField<uint32_t>("wake_reason") == battery::Power::Failure);
    assert(readField<uint32_t>("wake_count") == 4 && stops == 4 && resumes == 5);
    assert(hadc1.powered && readField<uint32_t>("assert_count") == 2);
    failFlash = true;
    writeField("default_sleep_seconds", 0u);
    advanceTime(1);
    assert(readField<uint32_t>("default_sleep_seconds") == 54);
    assert(!unlocked && readField<uint32_t>("assert_count") == 3);

    hrtc.fail = false;
    hadc1.missWakeSample = false;
    writeField("sleep_seconds", 60u);
    advanceTime(0);
    EXTI->sharedPending = true; // Packet start just before the bus is masked.
    advanceTime(250);
    assert(stops == 5 && clocks == 5 && !hrtc.seconds && !enabled[RTC_TAMP_IRQn]);
    assert(readField<uint32_t>("wake_reason") == battery::Power::Button);
    assert(!readField<uint32_t>("sleep_seconds"));
    assert(enabled[EXTI0_1_IRQn] && EXTI->IMR1 == GPIO_PIN_1);
    assert(!EXTI->sharedPending && !EXTI->fallingPending && !EXTI->fallingMask);
    assert(HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_3));

    // A switch already held at shutdown produces no new falling edge.
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_0, GPIO_PIN_RESET);
    writeField("sleep_until_button", true);
    advanceTime(0);
    advanceTime(250);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_0, GPIO_PIN_SET);
    assert(stops == 5 && clocks == 5 && resumes == 7);
    assert(readField<uint32_t>("wake_reason") == battery::Power::Button);
    assert(readField<uint32_t>("wake_count") == 6);
    assert(HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_3));
}
