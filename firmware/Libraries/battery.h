#include "project.h"

#ifdef ENABLE_BATTERY_MODULE

#include "FieldProtocol/fpCommon.hpp"
#include "stm32/stm32Battery.h"
#include "batteryPowerFields.hpp"

extern battery::PowerFields batteryPowerFields;

extern const fp::FieldTable batteryFieldTable;

void initialiseBattery(
        GPIO_TypeDef * standbyGpio,
        uint16_t standbyPin,
        GPIO_TypeDef * chargeGpio,
        uint16_t chargePin,
        const battery::Hardware& hardware);
void loopBattery(uint32_t ticks);

#endif
