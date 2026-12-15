// G030 dual-role SPI transport. Like stm32Node, consume the previous DMA on
// PS and start the next transfer before processing the previous packet.
#include "project.h"
#ifdef ENABLE_WIRELESS_MODULE
#include "stm32Wireless.h"

namespace wirelessBus {
using namespace microbus;
using wireless::Detector;
using wireless::valid;

namespace {
const WirelessBusConfig* hw;
Board* volatile active;
volatile bool externalStart, validMaster, failed;
volatile uint16_t lastStart;
Packet* incoming;
bool driving;
uint32_t nextStart, previousStart;

uint16_t ticks() { return __HAL_TIM_GET_COUNTER(hw->timer); }

void pinMode(GPIO_TypeDef* port, uint16_t pin, uint32_t mode, uint32_t pull) {
    GPIO_InitTypeDef io{};
    io.Pin = pin;
    io.Mode = mode;
    io.Pull = pull;
    io.Speed = GPIO_SPEED_FREQ_HIGH;
    io.Alternate = GPIO_AF0_SPI1;
    HAL_GPIO_Init(port, &io);
}

void miso(bool connected) {
    pinMode(hw->misoPort, hw->misoPin, connected ? GPIO_MODE_AF_PP : GPIO_MODE_INPUT, GPIO_NOPULL);
}

void releasePins() {
    // Disabling SPI immediately on an external PS prevents a second clock
    // source. Abort and reinitialise DMA later in foreground context.
    if (driving)
        pinMode(hw->misoPort, hw->clockAndMosiPins, GPIO_MODE_INPUT, GPIO_NOPULL);
    __HAL_SPI_DISABLE(hw->spi);
    miso(false);
}

bool received() {
    return incoming && HAL_SPI_GetState(hw->spi) == HAL_SPI_STATE_READY &&
           HAL_SPI_GetError(hw->spi) == HAL_SPI_ERROR_NONE;
}

void startDma(Packet* tx, Packet* rx) {
    auto* spi = hw->spi;
    constexpr auto words = kDmaBytes / sizeof(uint16_t);
    incoming = rx;
    __HAL_SPI_CLEAR_CRCERRFLAG(spi);
    auto* in = reinterpret_cast<uint8_t*>(rx);
    auto* out = reinterpret_cast<uint8_t*>(tx);
    HAL_StatusTypeDef result = tx ? HAL_SPI_TransmitReceive_DMA(spi, out, in, words)
                                  : HAL_SPI_Receive_DMA(spi, in, words);
    if (result != HAL_OK) {
        releasePins();
        failed = true;
    }
}
} // namespace

uint32_t micros() {
    // Only the foreground extends the timer. Call at least once per 65 ms.
    static uint32_t elapsed;
    elapsed += uint16_t(ticks() - elapsed);
    return elapsed;
}

void init(const WirelessBusConfig& config) {
    hw = &config;
    miso(false);
    if (HAL_TIM_Base_Start(hw->timer) != HAL_OK) NVIC_SystemReset();
}

void suspend() {
    active = nullptr;
    HAL_NVIC_DisableIRQ(EXTI0_1_IRQn);
    auto* spi = hw->spi;
    // Let an active master finish its last 384 us transfer before reset.
    if (driving) {
        const auto start = ticks();
        while (HAL_SPI_GetState(spi) != HAL_SPI_STATE_READY && uint16_t(ticks() - start) < 500) {}
    }
    releasePins();
    // The board reuses the DMA destination for the other role. Never
    // construct it over an outstanding write, even on the recovery path.
    if (HAL_SPI_GetState(spi) != HAL_SPI_STATE_READY &&
        HAL_SPI_Abort(spi) != HAL_OK) NVIC_SystemReset();
    __HAL_RCC_SPI1_FORCE_RESET();
    __HAL_RCC_SPI1_RELEASE_RESET();
    incoming = nullptr;
    driving = false;
    failed = false;
}

void resume(Board& board) {
    auto* spi = hw->spi;
    spi->Init.Mode = SPI_MODE_SLAVE;
    if (HAL_SPI_Init(spi) != HAL_OK) NVIC_SystemReset();
    pinMode(hw->misoPort, hw->clockAndMosiPins, GPIO_MODE_AF_PP, GPIO_NOPULL);
    miso(false);
    nextStart = previousStart = micros();
    __HAL_GPIO_EXTI_CLEAR_RISING_IT(hw->psPin);
    active = &board;
    HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
}

void packetStart(uint16_t pin) {
    auto* board = active;
    if (!board || pin != hw->psPin) return;
    externalStart = true;
    lastStart = ticks();
    if (board->role() == Role::Agent || failed) {
        releasePins();
        return;
    }
    if (HAL_SPI_GetState(hw->spi) != HAL_SPI_STATE_READY ||
        (HAL_SPI_GetError(hw->spi) & ~HAL_SPI_ERROR_CRC)) {
        releasePins();
        failed = true;
        return;
    }
    const bool ok = received();
    if (ok && Detector::isMasterFrame(*incoming, true)) validMaster = true;
    if (board->role() == Role::Listening) {
        startDma(nullptr, &board->probe());
        return;
    }
    auto& node = board->controller().wired;
    Packet *tx, *rx;
    node.fullDuplexBeginSlot(&tx, &rx, !ok);
    miso(tx != nullptr);
    startDma(tx, rx);
    node.fullDuplexEndSlot();
}

Events takeEvents() {
    if (failed && active) {
        auto* board = active;
        suspend();
        softAssert(false, "Wireless SPI recovery");
        resume(*board);
    }
    detail::InterruptGuard guard;
    Events result{externalStart, validMaster};
    externalStart = validMaster = false;
    return result;
}

void serviceController(Board& board) {
    // Forward immediately after PS, while DMA owns the bus. Keep the
    // interruptible radio SPI transactions outside this critical section.
    detail::InterruptGuard guard;
    if (uint16_t(ticks() - lastStart) < 120 && !failed) board.service();
}

void localSlot(Board& board, uint32_t nowUs) {
    if (int32_t(nowUs - nextStart) < 0 || externalStart || failed) return;
    if (!driving) {
        // A PS during master configuration must still release both outputs.
        detail::InterruptGuard guard;
        if (externalStart) return;
        if (!valid(board.agent().radio.nodeId)) return;
        hw->spi->Init.Mode = SPI_MODE_MASTER;
        hw->spi->Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16;
        if (HAL_SPI_Init(hw->spi) != HAL_OK) {
            failed = true;
            return;
        }
        miso(true);
        driving = true;
    }
    if (HAL_SPI_GetState(hw->spi) != HAL_SPI_STATE_READY) {
        if (nowUs - previousStart > 1000) failed = true;
        return;
    }
    HAL_NVIC_DisableIRQ(EXTI0_1_IRQn);
    if (externalStart || HAL_GPIO_ReadPin(hw->psPort, hw->psPin) ||
        __HAL_GPIO_EXTI_GET_RISING_IT(hw->psPin)) {
        HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
        return;
    }
    // Suppress only our own PS pulse. The line is an input between slots.
    CLEAR_BIT(EXTI->RTSR1, hw->psPin);
    HAL_GPIO_WritePin(hw->psPort, hw->psPin, GPIO_PIN_SET);
    pinMode(hw->psPort, hw->psPin, GPIO_MODE_OUTPUT_PP, GPIO_NOPULL);
    const auto start = ticks();
    auto& master = board.agent().wired;
    master.updateTimeUs(nowUs - previousStart);
    previousStart = nowUs;
    Packet *tx, *rx;
    master.fullDuplexBeginSlot(&tx, &rx, !received());
    // Wired nodes need time to arm their DMA after the PS edge.
    while (uint16_t(ticks() - start) < 50) {}
    startDma(tx, rx);
    HAL_GPIO_WritePin(hw->psPort, hw->psPin, GPIO_PIN_RESET);
    pinMode(hw->psPort, hw->psPin, GPIO_MODE_IT_RISING, GPIO_PULLDOWN);
    HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
    master.fullDuplexEndSlot();
    nextStart = micros() + 450;
}
} // namespace wirelessBus
#endif
