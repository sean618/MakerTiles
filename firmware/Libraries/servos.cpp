#include "servos.h"
#ifdef ENABLE_SERVO_MODULE

#include <stdio.h>
#include <math.h>
#include <string.h>


// Timer tick 1 us, period approximately 20 ms.
//    Prescalar: 47
//    Counter period: 20000

// PWM channel:
//    Mode:  PWM mode 1
//    Output compare preload:  enable

typedef struct sservoBoardDriver {
	TIM_HandleTypeDef * tim[NUM_SERVOS];
	uint32_t channel[NUM_SERVOS];
	uint16_t minPulseUsec[NUM_SERVOS];
	uint16_t maxPulseUsec[NUM_SERVOS];
    uint32_t angle[NUM_SERVOS];
} servoBoardDriver;

servoBoardDriver servoDrv = {};


// Validate the whole field slice before changing any channel. FieldProtocol
// supplies packed values starting at the requested offset, possibly unaligned.
static bool setServoField(fp::FieldEntry* field, fp::FieldIndex offset,
                          fp::FieldIndex count, uint8_t* data) {
    if (offset >= NUM_SERVOS || count > NUM_SERVOS - offset) return rejectFieldWrite("Invalid servo range");
    const bool angles = field->ptr == &servoDrv.angle[0];
    const bool minimum = field->ptr == &servoDrv.minPulseUsec[0];
    for (unsigned i = 0; i < count; ++i) {
        const auto channel = offset + i;
        uint32_t value = 0;
        memcpy(&value, data + i * field->size, field->size);
        if (angles) {
            if (value > 180) return rejectFieldWrite("Invalid servo angle");
        } else {
            const auto low = minimum ? value : servoDrv.minPulseUsec[channel];
            const auto high = minimum ? servoDrv.maxPulseUsec[channel] : value;
            if (!low || low >= high || high > __HAL_TIM_GET_AUTORELOAD(servoDrv.tim[channel]))
                return rejectFieldWrite("Invalid servo pulse");
        }
    }
    memcpy(static_cast<uint8_t*>(field->ptr) + offset * field->size, data, count * field->size);
    if (angles) {
        for (unsigned i = offset; i < offset + count; ++i) {
            const auto low = servoDrv.minPulseUsec[i];
            const auto pulse = low + servoDrv.angle[i] * (servoDrv.maxPulseUsec[i] - low) / 180;
            __HAL_TIM_SET_COMPARE(servoDrv.tim[i], servoDrv.channel[i], pulse);
        }
    }
    return true;
}

const fp::FieldEntry servosFields[] = {
    {&servoDrv.angle[0],        "angles",      NUM_SERVOS,  fp::FieldDataType::Uint,  4,  fp::FieldFlags::Gettable | fp::FieldFlags::Settable, setServoField, NULL, "degrees"},
    {&servoDrv.minPulseUsec[0], "min_pulses",  NUM_SERVOS,  fp::FieldDataType::Uint,  2,  fp::FieldFlags::Gettable | fp::FieldFlags::Settable, setServoField,       NULL, "micro-seconds"},
    {&servoDrv.maxPulseUsec[0], "max_pulses",  NUM_SERVOS,  fp::FieldDataType::Uint,  2,  fp::FieldFlags::Gettable | fp::FieldFlags::Settable, setServoField,       NULL, "micro-seconds"},
};
const fp::FieldTable servosFieldTable = {
    .fields = (fp::FieldEntry*) servosFields,
    .numFields = sizeof(servosFields)/sizeof(fp::FieldEntry)
};


// ======================== //

void initServos(TIM_HandleTypeDef * tims[], uint32_t timChannels[]) {
    for (uint8_t i=0; i<NUM_SERVOS; i++) {
        servoDrv.minPulseUsec[i] = 544;
        servoDrv.maxPulseUsec[i] = 2500;
        servoDrv.tim[i] = tims[i];
        servoDrv.channel[i] = timChannels[i];
        HAL_StatusTypeDef status = HAL_TIM_PWM_Start(tims[i], timChannels[i]);
		softAssert(status == HAL_OK, "Failed to start PWM");
    }
}

void loopServos(uint32_t ticks) {
}

#endif //ENABLE_SERVO_MODULE
