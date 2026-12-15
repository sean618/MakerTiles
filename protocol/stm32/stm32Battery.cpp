#include "project.h"
#ifdef ENABLE_BATTERY_MODULE
#include "stm32Battery.h"
#include "microbus/src/util.hpp"
#include "stm32Node.h"

namespace battery {

extern "C" const volatile uint64_t _batterySettings[];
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
            (reinterpret_cast<uint32_t>(_batterySettings) - FLASH_BASE) / FLASH_PAGE_SIZE, 1};
        uint32_t error;
        ok = HAL_FLASHEx_Erase(&erase, &error) == HAL_OK;
        if (ok) nextRecord = 0;
    }
    if (ok) {
        auto* dest = &_batterySettings[nextRecord++];
        ok = HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD,
                               reinterpret_cast<uint32_t>(dest), record) == HAL_OK && *dest == record;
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

void initPower(Power& power, const Hardware& hw) {
    configureWake(hw, GPIO_MODE_INPUT);
    HAL_GPIO_WritePin(hw.enablePort, hw.enablePin, GPIO_PIN_SET);
    loadSettings(power);
    power.begin(HAL_GetTick());
}

// EXTI0 and packet-start EXTI1 share an IRQ. Mask PS while the bus is
// unpowered. Keep both wake flags latched until the foreground samples them.
static Power::Reason waitForWake(const Hardware& hw, bool timed) {
    HAL_NVIC_DisableIRQ(EXTI0_1_IRQn);
    CLEAR_BIT(EXTI->IMR1, GPIO_PIN_1);
    __HAL_GPIO_EXTI_CLEAR_FALLING_IT(hw.wakePin);
    configureWake(hw, GPIO_MODE_IT_FALLING);
    HAL_GPIO_WritePin(hw.enablePort, hw.enablePin, GPIO_PIN_RESET);
    // Give the downstream rail time to discharge even for a held button.
    // PA0 retains any falling edge during this interval.
    HAL_Delay(50);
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
                HAL_PWR_EnterSTOPMode(PWR_MAINREGULATOR_ON, PWR_STOPENTRY_WFI);
            }
            HAL_NVIC_DisableIRQ(RTC_TAMP_IRQn);
            HAL_NVIC_DisableIRQ(EXTI0_1_IRQn);
        }
        HAL_ResumeTick();
        if (reason == Power::ColdBoot) hw.restoreClock();
    }
    HAL_GPIO_DeInit(hw.wakePort, hw.wakePin);
    configureWake(hw, GPIO_MODE_INPUT);
    __HAL_GPIO_EXTI_CLEAR_FALLING_IT(hw.wakePin);
    __HAL_GPIO_EXTI_CLEAR_RISING_IT(GPIO_PIN_1);
    HAL_NVIC_ClearPendingIRQ(EXTI0_1_IRQn);
    SET_BIT(EXTI->IMR1, GPIO_PIN_1);
    HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
    HAL_GPIO_WritePin(hw.enablePort, hw.enablePin, GPIO_PIN_SET);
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
    if (HAL_ADC_Stop_DMA(hw.adc) == HAL_OK) {
        if (!timed || HAL_RTCEx_SetWakeUpTimer_IT(hw.rtc, seconds - 1,
                                                  RTC_WAKEUPCLOCK_CK_SPRE_16BITS) == HAL_OK)
            reason = waitForWake(hw, timed);
        if (timed) {
            if (HAL_RTCEx_DeactivateWakeUpTimer(hw.rtc) != HAL_OK) reason = Power::Failure;
            __HAL_RTC_WAKEUPTIMER_CLEAR_FLAG(hw.rtc, RTC_FLAG_WUTF);
            HAL_NVIC_ClearPendingIRQ(RTC_TAMP_IRQn);
        }
    }
    softAssert(reason != Power::Failure, "Battery sleep failed");
    power.resume(HAL_GetTick(), reason);
    protocolResume();
    return true;
}
} // namespace battery
#endif
