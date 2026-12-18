#include "tileBus.hpp"
#include "esp32/wireFrame.hpp"
#include "driver/gpio.h"
#include "driver/spi_common_internal.h"
#include "esp_rom_gpio.h"
#include "esp_cpu.h"
#include "esp_spi_flash.h"
#include "esp_timer.h"
#include "hal/gdma_ll.h"
// IDF 4.4 declares overloaded C++ enum operators inside extern "C".
// This translation unit uses only the C register helpers.
#pragma push_macro("FLAG_ATTR")
#undef FLAG_ATTR
#define FLAG_ATTR(type)
#include "hal/spi_ll.h"
#pragma pop_macro("FLAG_ATTR")
#include "soc/gpio_struct.h"
#include "soc/gpio_sig_map.h"
#include "soc/lldesc.h"

namespace tileBus {
using namespace microbus;
using namespace microbus::esp32;
uint32_t late, errors, invalidRx, maxSetupCycles;
namespace {
constexpr gpio_num_t ps = GPIO_NUM_3, clk = GPIO_NUM_4, miso = GPIO_NUM_5, mosi = GPIO_NUM_10;
constexpr unsigned startBit = 1u << ps;
constexpr unsigned outputBits = (1u << clk) | (1u << mosi);
constexpr unsigned busBits = outputBits | (1u << miso) | startBit;
constexpr unsigned bits = 8 * kPacketSize;
static_assert(F_CPU == 160000000);
Board* board;
WireCodec codec;
WireFrame tx[2], rx;
unsigned staged;
bool haveReply;
lldesc_t txDesc{}, rxDesc{};
uint32_t txChan, rxChan, previousStart;
bool armed, driving;
volatile bool ones;
volatile bool enabled, edge, validMaster;
volatile uint32_t lastEdge;

inline unsigned cycles() {
    return esp_cpu_get_ccount();
}
inline void selectSlave(bool selected) {
    // PS is a warning pulse, not a chip select. Only the internal matrix
    // sees CS. Its rising edge ends the preceding transaction.
    GPIO.func_in_sel_cfg[FSPICS0_IN_IDX].func_sel =
        selected ? GPIO_MATRIX_CONST_ZERO_INPUT : GPIO_MATRIX_CONST_ONE_INPUT;
}
void routeOutput(gpio_num_t pin, unsigned signal) {
    GPIO.func_out_sel_cfg[pin].func_sel = signal;
    GPIO.func_out_sel_cfg[pin].oen_sel = 1; // GPIO_ENABLE controls high-Z
    GPIO.enable_w1tc.val = 1u << pin;
}

void stop() {
    gdma_ll_rx_stop(&GDMA, rxChan);
    gdma_ll_tx_stop(&GDMA, txChan);
    gdma_ll_rx_reset_channel(&GDMA, rxChan);
    gdma_ll_tx_reset_channel(&GDMA, txChan);
    armed = false;
}

void prepare(bool master) {
    auto hw = &GPSPI2;
    gdma_ll_rx_reset_channel(&GDMA, rxChan);
    gdma_ll_tx_reset_channel(&GDMA, txChan);
    spi_ll_dma_rx_fifo_reset(hw);
    spi_ll_dma_tx_fifo_reset(hw);
    if (!master) spi_ll_slave_reset(hw);
    spi_ll_infifo_full_clr(hw);
    spi_ll_outfifo_empty_clr(hw);
    spi_ll_dma_rx_enable(hw, true);
    spi_ll_dma_tx_enable(hw, true);
    rxDesc.length = 0;
    rxDesc.eof = 0;
    rxDesc.owner = 1;
    txDesc.owner = 1;
    txDesc.eof = 1;
    txDesc.buf = tx[staged].bytes;
    txDesc.length = sizeof(WireFrame);
    asm volatile("fence rw,rw" ::: "memory");
    gdma_ll_rx_set_desc_addr(&GDMA, rxChan, uint32_t(&rxDesc));
    gdma_ll_tx_set_desc_addr(&GDMA, txChan, uint32_t(&txDesc));
    gdma_ll_rx_start(&GDMA, rxChan);
    gdma_ll_tx_start(&GDMA, txChan);
    spi_ll_enable_mosi(hw, true);
    spi_ll_enable_miso(hw, true);
    spi_ll_clear_int_stat(hw);
}

bool received(Packet& packet, bool learning) {
    if (!armed) return false;
    armed = false;
    const unsigned start = cycles();
    while ((!spi_ll_usr_is_done(&GPSPI2) || rxDesc.owner) && cycles()-start < 480) {}
    asm volatile("fence rw,rw" ::: "memory");
    const unsigned length = spi_ll_slave_get_rcv_bitlen(&GPSPI2);
    if (!spi_ll_usr_is_done(&GPSPI2) || rxDesc.owner || rxDesc.length != sizeof(rx) ||
        (!driving && length != bits && length != bits-1)) {
        ++errors;
        stop();
        return false;
    }
    bool seed = ones;
    bool valid = codec.decode(rx, packet, seed, learning);
    if (valid && learning && Detector::isMasterFrame(packet, true)) ones = seed;
    return valid;
}

void slaveSlot(unsigned start) {
    const bool listening = board->role() == Role::Listening;
    auto* node = listening ? nullptr : &board->controller().wired;
    Packet* input = listening ? &board->probe() : node->rxBuffer();
    const bool ok = received(*input, listening);
    if (Detector::isMasterFrame(*input, ok)) validMaster = true;
    Packet* reply = nullptr;
    if (node) {
        node->fullDuplexBeginSlot(&reply, &input, !ok);
        if (!ok) ++invalidRx;
    }
    if (reply && haveReply) codec.refreshAck(tx[staged], reply->node.ackSeqNum);
    else reply = nullptr;
    prepare(false);
    // Reject a late start even if Wi-Fi delayed entry into this handler.
    // Never turn on a driver after the PS pulse has finished.
    auto elapsed = cycles()-start;
    if (elapsed > maxSetupCycles) maxSetupCycles = elapsed;
    if ((GPIO.in.val & startBit) && elapsed < 38*160) {
        spi_ll_slave_user_start(&GPSPI2);
        selectSlave(true);
        if (reply) GPIO.enable_w1ts.val = 1u << miso;
        armed = true;
    } else {
        ++late;
        stop();
    }
    if (node) {
        node->fullDuplexEndSlot();
        // DMA owns the current bank. Build the next candidate during
        // the 341 us shift, outside the master's 40 us setup window.
        staged ^= 1;
        auto candidate = node->preparedReply();
        haveReply = candidate != nullptr;
        if (candidate) codec.encode(candidate, tx[staged], ones);
    }
}

// The pin-release path must run even during flash operations. Drop the
// slot if the rest of the protocol in flash cannot be accessed.
void IRAM_ATTR onStart(void*) {
    const unsigned start = cycles();
    GPIO.status_w1tc.val = startBit;
    GPIO.enable_w1tc.val = busBits;
    selectSlave(false);
    edge = true;
    lastEdge = start;
    if (!enabled) return;
    if (!spi_flash_cache_enabled()) {
        armed = false;
        haveReply = false;
        ++late;
        return;
    }
    if (board->role() != Role::Agent) slaveSlot(start);
}

void localMaster(uint32_t now) {
    auto& agent = board->agent();
    if (!valid(agent.radio.nodeId) || edge) {
        if (armed) stop();
        GPIO.enable_w1tc.val = outputBits;
        return;
    }
    if (now-previousStart < 500) return;
    auto& master = agent.wired;
    bool ok = received(*master.rxBuffer(), false);
    master.updateTimeUs(now-previousStart);
    previousStart = now;
    Packet *packet, *input;
    master.fullDuplexBeginSlot(&packet, &input, !ok);
    codec.encode(packet, tx[staged], ones);
    prepare(true);
    {
        detail::InterruptGuard guard;
        if (edge || ((GPIO.in.val | GPIO.status.val) & startBit)) {
            stop();
        } else {
            // Ignore our own PS rising edge, then restore passive sensing.
            GPIO.pin[ps].int_type = GPIO_INTR_DISABLE;
            GPIO.out_w1ts.val = startBit;
            GPIO.enable_w1ts.val = startBit | outputBits;
            const unsigned pulse = cycles();
            GPSPI2.cmd.update = 1;
            while (cycles()-pulse < 50*160) {}
            if (!GPSPI2.cmd.update) {
                GPSPI2.cmd.usr = 1;
                armed = true;
            } else {
                ++errors;
                stop();
                GPIO.enable_w1tc.val = outputBits;
            }
            GPIO.out_w1tc.val = startBit;
            GPIO.enable_w1tc.val = startBit;
            GPIO.pin[ps].int_type = GPIO_INTR_POSEDGE;
        }
    }
    master.fullDuplexEndSlot();
}
}

void init(Board& b) {
    board = &b;
    codec.init();
    ESP_ERROR_CHECK(spicommon_periph_claim(SPI2_HOST, "Microbus") ? ESP_OK : ESP_FAIL);
    ESP_ERROR_CHECK(spicommon_dma_chan_alloc(SPI2_HOST, SPI_DMA_CH_AUTO, &txChan, &rxChan));
    rxDesc.buf = rx.bytes;
    txDesc.size = rxDesc.size = sizeof(WireFrame);
    gpio_config_t pins{};
    pins.pin_bit_mask = busBits;
    pins.mode = GPIO_MODE_INPUT;
    ESP_ERROR_CHECK(gpio_config(&pins));
    ESP_ERROR_CHECK(gpio_pulldown_en(ps));
    esp_rom_gpio_connect_in_signal(clk, FSPICLK_IN_IDX, false);
    esp_rom_gpio_connect_in_signal(mosi, FSPID_IN_IDX, false);
    esp_rom_gpio_connect_in_signal(miso, FSPIQ_IN_IDX, false);
    esp_rom_gpio_connect_in_signal(GPIO_MATRIX_CONST_ONE_INPUT, FSPICS0_IN_IDX, false);
    routeOutput(ps, SIG_GPIO_OUT_IDX);
    routeOutput(clk, FSPICLK_OUT_IDX);
    routeOutput(mosi, FSPID_OUT_IDX);
    routeOutput(miso, FSPIQ_OUT_IDX);
    ESP_ERROR_CHECK(gpio_isr_register(onStart, nullptr, ESP_INTR_FLAG_IRAM | ESP_INTR_FLAG_LEVEL3, nullptr));
    ESP_ERROR_CHECK(gpio_set_intr_type(ps, GPIO_INTR_POSEDGE));
    ESP_ERROR_CHECK(gpio_intr_enable(ps));
    resume();
}

void suspend() {
    detail::InterruptGuard guard;
    enabled = false;
    GPIO.enable_w1tc.val = busBits;
    selectSlave(false);
    stop();
}

void resume() {
    haveReply = false;
    driving = board->role() == Role::Agent;
    previousStart = esp_timer_get_time();
    if (driving) {
        spi_ll_master_init(&GPSPI2);
        spi_ll_master_set_mode(&GPSPI2, 0);
        spi_ll_master_select_cs(&GPSPI2, -1);
        spi_ll_master_set_clock(&GPSPI2, 80000000, 4000000, 128);
        GPSPI2.user.doutdin = 1;
        spi_ll_set_mosi_bitlen(&GPSPI2, bits);
        spi_ll_set_miso_bitlen(&GPSPI2, bits);
    } else {
        spi_ll_slave_init(&GPSPI2);
        spi_ll_slave_set_mode(&GPSPI2, 0, true);
    }
    enabled = true;
}

Events takeEvents() {
    detail::InterruptGuard guard;
    Events events{edge, validMaster};
    edge = validMaster = false;
    return events;
}
bool onesSeed() { return ones; }
void setAgentSeed(bool value) { if (driving) ones = value; }

void service(uint32_t now) {
    if (driving) {
        localMaster(now);
        board->service();
    } else if (board->role() == Role::Controller) {
        // Keep the controller's wired foreground work away from the next PS.
        if (cycles()-lastEdge < 120*160) {
            detail::InterruptGuard guard;
            board->service();
        }
        board->controller().stageDownlink();
    }
}
}
