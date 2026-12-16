#include "board.h"
#include "stm32/stm32Node.h"

SPI_HandleTypeDef hspi1, hspi2;
TIM_HandleTypeDef htim1, htim14, htim16, htim17;
I2S_HandleTypeDef hi2s1;
void protocolSendFields(fp::FieldIndex, fp::FieldIndex) {}
TIM_HandleTypeDef htim3;
I2C_HandleTypeDef hi2c1;
static const fp::FieldTable** tables;
static uint8_t tableCount;
bool suspended;
unsigned resumes;

void protocolInit(const fp::FieldTable* entries[], uint8_t count, fp::BoardInfo*,
                  SPI_HandleTypeDef*, uint32_t, GPIO_TypeDef*, uint16_t,
                  TIM_HandleTypeDef*, uint16_t) {
    tables = entries;
    tableCount = count;
}

const fp::FieldEntry& field(const char* name) {
    assert(!suspended);
    for (unsigned i = 0; i < tableCount; ++i) {
        const auto& table = *tables[i];
        for (unsigned j = 0; j < table.numFields; ++j) {
            const auto& f = table.fields[j];
            if (std::strcmp(f.name, name) == 0) {
                return f;
            }
        }
    }
    std::abort();
}

void protocol_GPIO_EXTI_Rising_Callback() {}
void protocol_TIM_PeriodElapsedCallback() {}
bool protocolPendingTx() { return false; }
void protocolSuspend() { assert(!suspended); suspended = true; }
void protocolResume() { assert(suspended); suspended = false; ++resumes; }
