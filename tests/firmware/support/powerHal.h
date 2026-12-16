#pragma once
// Only the HAL operations used by the power and measurement drivers.
#include <cassert>
#include <cstdlib>

enum { GPIO_MODE_INPUT, GPIO_MODE_OUTPUT_OD, GPIO_MODE_AF_PP, GPIO_MODE_ANALOG,
       GPIO_MODE_IT_FALLING, GPIO_SPEED_FREQ_LOW, GPIO_AF0_SPI1, GPIO_NOPULL, GPIO_PULLUP };
struct GPIO_InitTypeDef { unsigned Pin, Mode, Pull, Speed, Alternate; };
inline void __HAL_RCC_GPIOC_CLK_ENABLE() {}
struct Interrupts {
    unsigned IMR1 = GPIO_PIN_1;
    GPIO_TypeDef* fallingPort = nullptr;
    unsigned fallingMask = 0, fallingPending = 0;
    bool sharedPending = false;
};
inline Interrupts interrupts;
inline auto EXTI = &interrupts;
inline void HAL_GPIO_Init(GPIO_TypeDef* port, GPIO_InitTypeDef* pin) {
    if (pin->Mode != GPIO_MODE_IT_FALLING) return;
    EXTI->fallingPort = port;
    EXTI->fallingMask = pin->Pin;
    EXTI->IMR1 |= pin->Pin;
}
inline void HAL_GPIO_DeInit(GPIO_TypeDef* port, uint16_t pin) {
    if (port != EXTI->fallingPort) return;
    EXTI->fallingMask &= ~pin;
    EXTI->IMR1 &= ~pin;
}
inline void pulseLow(GPIO_TypeDef* port, uint16_t pin) {
    assert(HAL_GPIO_ReadPin(port, pin) == GPIO_PIN_SET);
    HAL_GPIO_WritePin(port, pin, GPIO_PIN_RESET);
    if (port == EXTI->fallingPort && (EXTI->fallingMask & pin)) {
        EXTI->fallingPending |= pin;
        if (EXTI->IMR1 & pin) EXTI->sharedPending = true;
    }
    HAL_GPIO_WritePin(port, pin, GPIO_PIN_SET);
}
#define CLEAR_BIT(reg, bits) ((reg) &= ~(bits))
#define SET_BIT(reg, bits) ((reg) |= (bits))
inline bool __HAL_GPIO_EXTI_GET_FALLING_IT(unsigned pin) { return EXTI->fallingPending & pin; }
inline void __HAL_GPIO_EXTI_CLEAR_FALLING_IT(unsigned pin) { EXTI->fallingPending &= ~pin; }
inline void __HAL_GPIO_EXTI_CLEAR_RISING_IT(unsigned) {}
enum { EXTI0_1_IRQn, RTC_TAMP_IRQn };
inline bool enabled[2];
inline void HAL_NVIC_EnableIRQ(int irq) { enabled[irq] = true; }
inline void HAL_NVIC_DisableIRQ(int irq) { enabled[irq] = false; }
inline void HAL_NVIC_ClearPendingIRQ(int irq) {
    if (irq == EXTI0_1_IRQn) EXTI->sharedPending = false;
}
inline void NVIC_SystemReset() { std::abort(); }
inline bool tickStopped;
inline void HAL_SuspendTick() { tickStopped = true; }
inline void HAL_ResumeTick() { tickStopped = false; }
inline void __DSB() {}

struct RTC_HandleTypeDef { unsigned seconds = 0; bool expired = false, fail = false; };
enum { RTC_WAKEUPCLOCK_CK_SPRE_16BITS, RTC_FLAG_WUTF, PWR_LOWPOWERREGULATOR_ON,
       PWR_STOPENTRY_WFI };
inline HAL_StatusTypeDef HAL_RTCEx_SetWakeUpTimer_IT(RTC_HandleTypeDef* rtc,
                                                      uint32_t count, int) {
    if (rtc->fail) return HAL_ERROR;
    rtc->seconds = count + 1;
    return HAL_OK;
}
inline HAL_StatusTypeDef HAL_RTCEx_DeactivateWakeUpTimer(RTC_HandleTypeDef* rtc) {
    rtc->seconds = 0;
    return HAL_OK;
}
inline bool __HAL_RTC_WAKEUPTIMER_GET_FLAG(RTC_HandleTypeDef* rtc, int) { return rtc->expired; }
inline void __HAL_RTC_WAKEUPTIMER_CLEAR_FLAG(RTC_HandleTypeDef* rtc, int) { rtc->expired = false; }
void HAL_PWR_EnterSTOPMode(int, int);

struct ADC_HandleTypeDef {
    bool powered = true;
    uint32_t* buffer = nullptr;
    bool missWakeSample = false;
    unsigned wakeSamples = 0;
};
extern "C" void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef*);
inline HAL_StatusTypeDef HAL_ADC_Start_DMA(ADC_HandleTypeDef* adc, uint32_t* data, unsigned n) {
    assert(adc->powered && n == 2);
    adc->buffer = data;
    if (!HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_3)) {
        assert(HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_15));
        ++adc->wakeSamples;
        if (adc->missWakeSample) return HAL_OK;
        data[0] = 0;
        data[1] = 2450;
    } else {
        data[0] = 256;
        data[1] = 2400;
    }
    HAL_ADC_ConvCpltCallback(adc);
    return HAL_OK;
}
inline HAL_StatusTypeDef HAL_ADC_Init(ADC_HandleTypeDef* adc) {
    adc->powered = true;
    return HAL_OK;
}
inline HAL_StatusTypeDef HAL_ADCEx_Calibration_Start(ADC_HandleTypeDef* adc) {
    assert(adc->powered);
    return HAL_OK;
}
inline HAL_StatusTypeDef HAL_ADC_Stop_DMA(ADC_HandleTypeDef* adc) {
    adc->buffer = nullptr;
    return HAL_OK;
}
inline HAL_StatusTypeDef HAL_ADCEx_DisableVoltageRegulator(ADC_HandleTypeDef* adc) {
    assert(!adc->buffer);
    adc->powered = false;
    return HAL_OK;
}

constexpr unsigned FLASH_PAGE_SIZE = 2048;
extern "C" volatile uint64_t _batterySettings[FLASH_PAGE_SIZE/8];
#define FLASH_BASE (reinterpret_cast<uintptr_t>(_batterySettings) - 15 * FLASH_PAGE_SIZE)
enum { FLASH_TYPEERASE_PAGES, FLASH_BANK_1, FLASH_TYPEPROGRAM_DOUBLEWORD };
struct FLASH_EraseInitTypeDef { unsigned type, bank, page, count; };
inline bool unlocked, failFlash;
inline unsigned writes;
inline HAL_StatusTypeDef HAL_FLASH_Unlock() { unlocked = true; return HAL_OK; }
inline void HAL_FLASH_Lock() { unlocked = false; }
inline HAL_StatusTypeDef HAL_FLASHEx_Erase(FLASH_EraseInitTypeDef* erase, uint32_t*) {
    assert(unlocked && erase->page == 15 && erase->count == 1);
    for (auto& record : _batterySettings) record = UINT64_MAX;
    return HAL_OK;
}
inline HAL_StatusTypeDef HAL_FLASH_Program(int, uintptr_t dest, uint64_t record) {
    assert(unlocked);
    if (failFlash) return HAL_ERROR;
    auto ptr = reinterpret_cast<volatile uint64_t*>(dest);
    assert(*ptr == UINT64_MAX);
    *ptr = record;
    ++writes;
    return HAL_OK;
}
