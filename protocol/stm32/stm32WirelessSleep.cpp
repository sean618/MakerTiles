#include "project.h"
#ifdef ENABLE_WIRELESS_MODULE
#include "stm32Wireless.h"

namespace wirelessBus {
bool sleep(uint32_t seconds, const WirelessBusConfig& config) {
    auto* rtc = config.rtc;
    // LSI divided by 128 and 250 gives a nominal one-second tick.
    if (HAL_RTCEx_SetWakeUpTimer_IT(rtc, seconds - 1, RTC_WAKEUPCLOCK_CK_SPRE_16BITS) != HAL_OK)
        return false;

    HAL_SuspendTick();
    {
        // Keep the wake interrupt pending through WFI, even if the timer
        // expires just before Stop 0. No HAL timeouts inside this guard.
        microbus::detail::InterruptGuard guard;
        HAL_NVIC_EnableIRQ(RTC_TAMP_IRQn);
        __DSB();
        HAL_PWR_EnterSTOPMode(PWR_MAINREGULATOR_ON, PWR_STOPENTRY_WFI);
        HAL_NVIC_DisableIRQ(RTC_TAMP_IRQn);
    }
    HAL_ResumeTick();
    config.restoreClock();

    const bool elapsed = __HAL_RTC_WAKEUPTIMER_GET_FLAG(rtc, RTC_FLAG_WUTF);
    const auto result = HAL_RTCEx_DeactivateWakeUpTimer(rtc);
    __HAL_RTC_WAKEUPTIMER_CLEAR_FLAG(rtc, RTC_FLAG_WUTF);
    HAL_NVIC_ClearPendingIRQ(RTC_TAMP_IRQn);
    return elapsed && result == HAL_OK;
}
} // namespace wirelessBus
#endif
