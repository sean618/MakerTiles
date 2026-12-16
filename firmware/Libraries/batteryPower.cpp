#include "project.h"
#ifdef ENABLE_BATTERY_MODULE
#include "battery.h"
#include "microbus/src/util.hpp"
#include "stm32/stm32Node.h"

namespace battery {

extern "C" volatile uint64_t _batterySettings[];
namespace {
constexpr unsigned records = FLASH_PAGE_SIZE / sizeof(uint64_t);
unsigned nextRecord;
uint32_t saved;
}

// A single doubleword per policy change, never per wake. A torn write is
// skipped on boot. Only erase the dedicated page after 256 changes.
void loadSettings(Power& power) {
    for (nextRecord = 0; nextRecord < records; ++nextRecord) {
        const auto record = _batterySettings[nextRecord];
        if (record == UINT64_MAX) break;
        power.restoreRecord(record);
    }
    saved = power.settings();
}

static void saveSettings(Power& power, uint32_t value) {
    if (value == saved) return;
    const auto record = Power::record(value);
    bool ok = HAL_FLASH_Unlock() == HAL_OK;
    if (ok && nextRecord == records) {
        FLASH_EraseInitTypeDef erase{FLASH_TYPEERASE_PAGES, FLASH_BANK_1,
            uint32_t((reinterpret_cast<uintptr_t>(_batterySettings) - FLASH_BASE) / FLASH_PAGE_SIZE), 1};
        uint32_t error;
        ok = HAL_FLASHEx_Erase(&erase, &error) == HAL_OK;
        if (ok) nextRecord = 0;
    }
    if (ok) {
        auto* dest = &_batterySettings[nextRecord++];
        ok = HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD,
                               reinterpret_cast<uintptr_t>(dest), record) == HAL_OK && *dest == record;
    }
    HAL_FLASH_Lock();
    if (ok) saved = value;
    else {
        // Avoid a write storm on a failing device. Readback reports the
        // previous policy and the assertion field records the error.
        microbus::detail::InterruptGuard guard;
        if (power.settings() == value) power.restore(saved);
        softAssert(false, "Settings write");
    }
}

static void configureWake(const Hardware& hw, uint32_t mode) {
    GPIO_InitTypeDef pin{};
    pin.Pin = hw.wakePin;
    pin.Mode = mode;
    pin.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(hw.wakePort, &pin);
}

static void startBoost(const Hardware& hw) {
    // D1 supplies only the sleeping board. Let U5 finish precharge and
    // soft start before Q6 connects the bus and its input capacitors.
    constexpr uint32_t boostStartupMs = 10;
    HAL_GPIO_WritePin(hw.boostPort, hw.boostPin, GPIO_PIN_SET);
    HAL_Delay(boostStartupMs);
}

void initPower(Power& power, const Hardware& hw) {
    // R18 pulls up to the cell, which can exceed VDD. Never drive high.
    __HAL_RCC_GPIOC_CLK_ENABLE();
    HAL_GPIO_WritePin(hw.boostPort, hw.boostPin, GPIO_PIN_SET);
    GPIO_InitTypeDef boost{};
    boost.Pin = hw.boostPin;
    boost.Mode = GPIO_MODE_OUTPUT_OD;
    boost.Pull = GPIO_NOPULL;
    boost.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(hw.boostPort, &boost);
    configureWake(hw, GPIO_MODE_INPUT);
    startBoost(hw);
    HAL_GPIO_WritePin(hw.enablePort, hw.enablePin, GPIO_PIN_SET);
    loadSettings(power);
    power.begin(HAL_GetTick());
}

// SPI1 is already reset and EXTI1 masked. Leave PA0 and the two
// power controls alone. Restore MISO as an input until the node owns it.
static void configureIdlePins(bool asleep) {
    GPIO_InitTypeDef pins{};
    pins.Pin = GPIO_PIN_1 | GPIO_PIN_6;
    pins.Mode = asleep ? GPIO_MODE_ANALOG : GPIO_MODE_INPUT;
    pins.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &pins);
    pins.Pin = GPIO_PIN_5 | GPIO_PIN_7;
    pins.Mode = asleep ? GPIO_MODE_ANALOG : GPIO_MODE_AF_PP;
    pins.Alternate = GPIO_AF0_SPI1;
    pins.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOA, &pins);
    pins.Pin = GPIO_PIN_0 | GPIO_PIN_3;
    pins.Mode = asleep ? GPIO_MODE_ANALOG : GPIO_MODE_INPUT;
    pins.Pull = asleep ? GPIO_NOPULL : GPIO_PULLUP;
    HAL_GPIO_Init(GPIOB, &pins);
}

// EXTI0 and packet-start EXTI1 share an IRQ. Mask PS while the bus is
// unpowered. Keep both wake flags latched until the foreground samples them.
static Power::Reason waitForWake(const Hardware& hw, bool timed) {
    HAL_NVIC_DisableIRQ(EXTI0_1_IRQn);
    CLEAR_BIT(EXTI->IMR1, GPIO_PIN_1);
    // A packet start just before masking can leave the shared IRQ pending.
    // With PRIMASK set across WFI no ISR will consume it, so drain it
    // before arming PA0 or every Stop attempt can return immediately.
    __HAL_GPIO_EXTI_CLEAR_RISING_IT(GPIO_PIN_1);
    HAL_NVIC_ClearPendingIRQ(EXTI0_1_IRQn);
    __HAL_GPIO_EXTI_CLEAR_FALLING_IT(hw.wakePin);
    configureWake(hw, GPIO_MODE_IT_FALLING);
    configureIdlePins(true);
    HAL_GPIO_WritePin(hw.enablePort, hw.enablePin, GPIO_PIN_RESET);
    // Give the downstream rail time to discharge even for a held button.
    // PA0 retains any falling edge during this interval.
    HAL_Delay(50);
    HAL_GPIO_WritePin(hw.boostPort, hw.boostPin, GPIO_PIN_RESET);
    Power::Reason reason = Power::ColdBoot;
    while (reason == Power::ColdBoot) {
        HAL_SuspendTick();
        {
            microbus::detail::InterruptGuard guard;
            HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
            if (timed) HAL_NVIC_EnableIRQ(RTC_TAMP_IRQn);
            if (__HAL_GPIO_EXTI_GET_FALLING_IT(hw.wakePin) ||
                HAL_GPIO_ReadPin(hw.wakePort, hw.wakePin) == GPIO_PIN_RESET)
                reason = Power::Button;
            else if (timed && __HAL_RTC_WAKEUPTIMER_GET_FLAG(hw.rtc, RTC_FLAG_WUTF))
                reason = Power::Timer;
            else {
                __DSB();
                HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI);
            }
            HAL_NVIC_DisableIRQ(RTC_TAMP_IRQn);
            HAL_NVIC_DisableIRQ(EXTI0_1_IRQn);
        }
        HAL_ResumeTick();
        if (reason == Power::ColdBoot) hw.restoreClock();
    }
    configureIdlePins(false);
    HAL_GPIO_DeInit(hw.wakePort, hw.wakePin);
    configureWake(hw, GPIO_MODE_INPUT);
    __HAL_GPIO_EXTI_CLEAR_FALLING_IT(hw.wakePin);
    __HAL_GPIO_EXTI_CLEAR_RISING_IT(GPIO_PIN_1);
    HAL_NVIC_ClearPendingIRQ(EXTI0_1_IRQn);
    SET_BIT(EXTI->IMR1, GPIO_PIN_1);
    HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
    startBoost(hw);
    return reason;
}

bool servicePower(Power& power, const Hardware& hw, uint32_t now) {
    uint32_t settings;
    {
        microbus::detail::InterruptGuard guard;
        settings = power.settings();
        power.restore(settings);
    }
    saveSettings(power, settings);
    uint32_t seconds;
    {
        microbus::detail::InterruptGuard guard;
        if (power.settings() != saved) return false;
        seconds = power.poll(now, protocolPendingTx());
        if (!seconds) return false;
        protocolSuspend();
    }
    auto reason = Power::Failure;
    const bool timed = seconds != Power::buttonOnly;
    if (HAL_ADC_Stop_DMA(hw.adc) == HAL_OK &&
        HAL_ADCEx_DisableVoltageRegulator(hw.adc) == HAL_OK) {
        if (!timed || HAL_RTCEx_SetWakeUpTimer_IT(hw.rtc, seconds - 1,
                                                  RTC_WAKEUPCLOCK_CK_SPRE_16BITS) == HAL_OK)
            reason = waitForWake(hw, timed);
        const bool outputsOff = reason != Power::Failure;
        if (timed) {
            if (HAL_RTCEx_DeactivateWakeUpTimer(hw.rtc) != HAL_OK) reason = Power::Failure;
            __HAL_RTC_WAKEUPTIMER_CLEAR_FLAG(hw.rtc, RTC_FLAG_WUTF);
            HAL_NVIC_ClearPendingIRQ(RTC_TAMP_IRQn);
        }
        // HAL_ADC_Init restores the saved sequencer ranks and regulator,
        // including when the RTC could not be armed.
        if (HAL_ADC_Init(hw.adc) != HAL_OK ||
            HAL_ADCEx_Calibration_Start(hw.adc) != HAL_OK)
            NVIC_SystemReset();
        if (outputsOff) {
            sampleBeforeLoad(hw);
            HAL_GPIO_WritePin(hw.enablePort, hw.enablePin, GPIO_PIN_SET);
        }
    }
    softAssert(reason != Power::Failure, "Battery sleep failed");
    power.resume(HAL_GetTick(), reason);
    protocolResume();
    return true;
}
} // namespace battery
#endif
