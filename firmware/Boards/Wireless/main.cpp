// Wireless v0.5, STM32G030F6. The SPI1 DMA link and SPI2 radio run independently.
#include <stm32g0xx.h>
#include "wireless/board.hpp"

using namespace microbus;
using namespace microbus::wireless;

extern "C" void _init() {}
namespace microbus {
void assertFailed(const char*, std::size_t) noexcept { NVIC_SystemReset(); }
}

namespace {
Board board;
Detector detector;
constexpr uint32_t ps = 1u << 1, irq = 1u << 2, ce = 1u << 11, csn = 1u << 14;
volatile bool external = false;
volatile bool heard = false;
volatile bool drive = false;
volatile bool switching = false;
Packet probe;
Packet* incoming;
uint32_t lastWire;
bool busy;

void mode(GPIO_TypeDef* port, unsigned pin, unsigned value) {
    const auto shift = 2 * pin;
    port->MODER = (port->MODER & ~(3u << shift)) | value << shift;
}
void clocks() {
    FLASH->ACR = FLASH_ACR_PRFTEN | FLASH_ACR_LATENCY_2;
    RCC->PLLCFGR = RCC_PLLCFGR_PLLSRC_HSI | (8u << RCC_PLLCFGR_PLLN_Pos) |
                   RCC_PLLCFGR_PLLR_0 | RCC_PLLCFGR_PLLREN;
    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY)) {}
    RCC->CFGR = RCC_CFGR_SW_1;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_1) {}
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN | RCC_IOPENR_GPIOBEN | RCC_IOPENR_GPIOCEN;
    RCC->APBENR1 |= RCC_APBENR1_TIM3EN | RCC_APBENR1_SPI2EN;
    RCC->APBENR2 |= RCC_APBENR2_SPI1EN;
    RCC->AHBENR |= RCC_AHBENR_DMA1EN;
    TIM3->PSC = 63;
    TIM3->ARR = 65535;
    TIM3->EGR = TIM_EGR_UG;
    TIM3->CR1 = TIM_CR1_CEN;
    GPIOA->PUPDR = (GPIOA->PUPDR & ~0x3cu) | (2u << 2) | (1u << 4);
    GPIOA->OSPEEDR |= 0x00c0fffcu;
    GPIOB->OSPEEDR |= 3u << 16;
    GPIOC->BSRR = csn;
    GPIOA->BRR = ce;
    mode(GPIOA, 1, 0);
    mode(GPIOA, 2, 0);
    mode(GPIOA, 11, 1);
    mode(GPIOC, 14, 1);
    GPIOA->AFR[0] = 1u << 16;
    GPIOB->AFR[1] = 1;
    mode(GPIOB, 8, 2);
    mode(GPIOA, 3, 2);
    mode(GPIOA, 4, 2);
    mode(GPIOA, 5, 2);
    mode(GPIOA, 6, 0);
    mode(GPIOA, 7, 2);
    SPI2->CR2 = SPI_CR2_FRXTH | (7u << SPI_CR2_DS_Pos);
    SPI2->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_BR_1 | SPI_CR1_SPE;
    DMAMUX1_Channel0->CCR = 16; // SPI1_RX
    DMAMUX1_Channel1->CCR = 17; // SPI1_TX
}
uint16_t ticks() { return TIM3->CNT; }
void delay(uint16_t us) {
    const auto start = ticks();
    while (uint16_t(ticks() - start) < us) {}
}
// Called only by the main loop, at intervals shorter than one TIM3 wrap.
uint32_t now() {
    static uint32_t elapsed;
    elapsed += uint16_t(ticks() - elapsed);
    return elapsed;
}

namespace rf {
uint8_t byte(uint8_t value) {
    auto* dr = reinterpret_cast<volatile uint8_t*>(&SPI2->DR);
    *dr = value;
    while (!(SPI2->SR & SPI_SR_RXNE)) {}
    return *dr;
}
uint8_t command(uint8_t cmd, uint8_t* data = nullptr, unsigned len = 0, bool read = false) {
    GPIOC->BRR = csn;
    auto status = byte(cmd);
    for (unsigned i = 0; i < len; ++i) {
        auto v = byte(read ? 0xff : data[i]);
        if (read) data[i] = v;
    }
    while (SPI2->SR & SPI_SR_BSY) {}
    GPIOC->BSRR = csn;
    return status;
}
void reg(uint8_t address, uint8_t value) { command(0x20 | address, &value, 1); }
void listen() {
    GPIOA->BRR = ce;
    reg(7, 0x70);
    reg(0, 0x0f); // two-byte CRC, powered, PRX
    GPIOA->BSRR = ce;
}
void init() {
    GPIOA->BRR = ce;
    reg(1, 0); // all reliability is provided by Microbus
    reg(2, 1);
    reg(3, 3);
    reg(4, 0);
    reg(5, 42);
    reg(6, 0x06); // 1 Mbit/s
    uint8_t address[] = {0x4d, 0x54, 0xb6, 0x32, 0xac};
    command(0x2a, address, 5);
    command(0x30, address, 5);
    reg(0x11, 32);
    command(0xe1);
    command(0xe2);
    listen();
    delay(2000);
}
void transmit(Payload& data) {
    GPIOA->BRR = ce;
    reg(0, 0x0e);
    command(0xa0, data.data(), data.size());
    GPIOA->BSRR = ce;
    delay(15);
    GPIOA->BRR = ce;
}
} // namespace rf

void stopWire() {
    mode(GPIOA, 6, 0);
    DMA1_Channel1->CCR = DMA1_Channel2->CCR = 0;
    RCC->APBRSTR2 |= RCC_APBRSTR2_SPI1RST;
    RCC->APBRSTR2 &= ~RCC_APBRSTR2_SPI1RST;
}
void startWire(Packet* tx, Packet* rx, bool master) {
    incoming = rx;
    constexpr auto flags = DMA_CCR_MINC | DMA_CCR_PSIZE_0 | DMA_CCR_MSIZE_0;
    DMA1->IFCR = 0xff;
    DMA1_Channel1->CPAR = DMA1_Channel2->CPAR = reinterpret_cast<uint32_t>(&SPI1->DR);
    DMA1_Channel1->CMAR = reinterpret_cast<uint32_t>(rx);
    DMA1_Channel1->CNDTR = kDmaBytes / 2;
    DMA1_Channel1->CCR = flags | DMA_CCR_EN;
    SPI1->CRCPR = 7;
    SPI1->CR2 = SPI_CR2_DS | SPI_CR2_RXDMAEN;
    SPI1->CR1 = SPI_CR1_CRCL | SPI_CR1_CRCEN | SPI_CR1_SSM |
        (master ? SPI_CR1_MSTR | SPI_CR1_SSI | SPI_CR1_BR_1 | SPI_CR1_BR_0 : 0);
    if (tx) {
        DMA1_Channel2->CMAR = reinterpret_cast<uint32_t>(tx);
        DMA1_Channel2->CNDTR = kDmaBytes / 2;
        DMA1_Channel2->CCR = flags | DMA_CCR_DIR | DMA_CCR_EN;
        SPI1->CR2 |= SPI_CR2_TXDMAEN;
    }
    mode(GPIOA, 6, tx || master ? 2 : 0);
    SPI1->CR1 |= SPI_CR1_SPE;
}
bool frameOK() {
    return incoming && !DMA1_Channel1->CNDTR && (SPI1->SR & SPI_SR_RXNE) &&
           !(SPI1->SR & (SPI_SR_CRCERR | SPI_SR_OVR));
}
void releaseBus() {
    stopWire();
    mode(GPIOA, 5, 0);
    mode(GPIOA, 7, 0);
    mode(GPIOA, 1, 0);
    drive = false;
    EXTI->RPR1 = ps;
    EXTI->IMR1 |= ps;
}
} // namespace

extern "C" void EXTI0_1_IRQHandler() {
    EXTI->RPR1 = ps;
    external = true;
    if (drive) {
        releaseBus();
        return;
    }
    if (switching) return;
    const bool ok = frameOK();
    if (incoming && Detector::isMasterFrame(*incoming, ok)) heard = true;
    stopWire();
    Packet* tx = nullptr;
    Packet* rx = &probe;
    if (board.role() == Role::Controller) {
        auto& node = board.controller().wired;
        node.fullDuplexBeginSlot(&tx, &rx, !ok);
        startWire(tx, rx, false);
        node.fullDuplexEndSlot();
    } else startWire(nullptr, rx, false);
}

namespace {
uint32_t radioDue, wireDue;
bool transmitting, receiving;
Payload data;

void radioTick(uint32_t t) {
    if (!(GPIOA->IDR & irq)) {
        const auto status = rf::command(0xff);
        if (status & 0x40) {
            rf::command(0x61, data.data(), 32, true);
            rf::reg(7, 0x40);
            if (receiving && board.role() == Role::Agent) {
                auto& a = board.agent();
                // Approximate time from beginning SPI load to RX_DR at 1 Mbit/s.
                a.slot.receive(a.radio, &data, t - 510);
                radioDue = a.slot.nextBoundaryUs();
                receiving = false;
            } else if (receiving && board.role() == Role::Controller) {
                auto& c = board.controller();
                c.slot.receive(c.radio, &data);
                receiving = false;
            }
        }
        if (status & 0x20) {
            rf::listen();
            transmitting = false;
        }
    }
    if (int32_t(t - radioDue) < 0) return;
    radioDue += BoardFrame::slotUs;
    if (transmitting) {
        rf::command(0xe1);
        rf::listen();
        transmitting = false;
    }
    if (board.role() == Role::Controller) {
        auto& c = board.controller();
        if (receiving) c.slot.receive(c.radio, nullptr);
        transmitting = c.slot.begin(c.radio, data);
    } else if (board.role() == Role::Agent) {
        auto& a = board.agent();
        if (receiving) a.slot.receive(a.radio, nullptr, t);
        transmitting = a.slot.begin(a.radio, data, t);
    }
    receiving = !transmitting;
    if (transmitting) rf::transmit(data);
}

void localSlot(uint32_t t) {
    if (int32_t(t - wireDue) < 0 || (!busy && !valid(board.agent().radio.nodeId))) return;
    auto& master = board.agent().wired;
    // Keep PS high impedance between pulses so an external PS edge
    // immediately releases SCK/MOSI, even while a local DMA is running.
    if (external || (GPIOA->IDR & ps)) return;
    const bool ok = busy && frameOK();
    stopWire();
    EXTI->IMR1 &= ~ps;
    drive = true;
    GPIOA->BSRR = ps;
    mode(GPIOA, 1, 1);
    mode(GPIOA, 5, 2);
    mode(GPIOA, 7, 2);
    const auto start = ticks();
    Packet *tx, *rx;
    master.updateTimeUs(t - lastWire);
    lastWire = t;
    master.fullDuplexBeginSlot(&tx, &rx, !ok);
    while (uint16_t(ticks() - start) < 50) {}
    startWire(tx, rx, true);
    GPIOA->BRR = ps;
    mode(GPIOA, 1, 0);
    EXTI->RPR1 = ps;
    EXTI->IMR1 |= ps;
    master.fullDuplexEndSlot();
    wireDue = now() + 450; // 384 us for 192 bytes at 4 MHz plus margin
    busy = true;
}
} // namespace

int main() {
    clocks();
    const auto* words = reinterpret_cast<const uint32_t*>(UID_BASE);
    const uint64_t uid = (uint64_t(words[0] ^ words[2]) << 32) | words[1];
    delay(50000);
    delay(50000);
    rf::init();
    EXTI->RTSR1 |= ps;
    EXTI->RPR1 = ps;
    EXTI->IMR1 |= ps;
    NVIC_EnableIRQ(EXTI0_1_IRQn);
    uint32_t previous = now();
    for (;;) {
        const auto t = now();
        bool edge, good;
        {
            detail::InterruptGuard guard;
            edge = external;
            good = heard;
            external = heard = false;
        }
        const auto next = detector.observe(t, edge, good);
        if (next != board.role()) {
            switching = true;
            releaseBus();
            incoming = nullptr;
            busy = false;
            board.select(next, uid);
            mode(GPIOA, 5, 2);
            mode(GPIOA, 7, 2);
            receiving = transmitting = false;
            rf::command(0xe2);
            rf::command(0xe1);
            rf::listen();
            lastWire = wireDue = radioDue = now();
            previous = lastWire;
            switching = false;
            continue;
        }
        if (next == Role::Listening) continue;
        if (next == Role::Controller) board.controller().wired.updateTimeUs(t - previous);
        previous = t;
        radioTick(t);
        if (next == Role::Agent) localSlot(now());
        board.service();
    }
}
