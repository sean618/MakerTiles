// Fixed-size nRF24L01 packets. Microbus owns retries and acknowledgements.
#include "nrf24.h"
#ifdef ENABLE_WIRELESS_MODULE
#include "stm32g0xx_ll_spi.h"

enum {
    WRITE_REGISTER = 0x20, READ_PAYLOAD = 0x61, WRITE_PAYLOAD = 0xa0,
    FLUSH_TX = 0xe1, FLUSH_RX = 0xe2, NO_OPERATION = 0xff,
    CONFIG = 0, EN_AA = 1, EN_RXADDR = 2, SETUP_AW = 3, SETUP_RETR = 4,
    RF_CH = 5, RF_SETUP = 6, STATUS = 7, RX_ADDR_P0 = 10, TX_ADDR = 16, RX_PW_P0 = 17,
    FIFO_STATUS = 0x17, FIFO_TX_FULL = 0x20, FIFO_TX_EMPTY = 0x10, FIFO_RX_EMPTY = 1,
    RX_DR = 0x40, TX_DS = 0x20, MAX_RT = 0x10,
    CRC16 = 0x0c, POWER_UP = 2, RECEIVE = 1,
    SPI_TIMEOUT_MS = 2
};

static const Nrf24Config* radio;
static bool rxPending;

static void enable(GPIO_PinState state) {
    HAL_GPIO_WritePin(radio->enablePort, radio->enablePin, state);
}

static bool command(uint8_t cmd, const uint8_t* tx, uint8_t* rx, unsigned size) {
    // Pipeline the next byte while the previous one shifts out. At most
    // two replies can accumulate in the four-byte RX FIFO, including
    // during a wired PS interrupt. Drain both before raising CSN.
    SPI_HandleTypeDef* spi = radio->spi;
    const uint32_t start = HAL_GetTick();
    __HAL_SPI_ENABLE(spi);
    HAL_GPIO_WritePin(radio->selectPort, radio->selectPin, GPIO_PIN_RESET);
    bool ok = false;
    while (!__HAL_SPI_GET_FLAG(spi, SPI_FLAG_TXE))
        if (HAL_GetTick() - start >= SPI_TIMEOUT_MS) goto done;
    LL_SPI_TransmitData8(spi->Instance, cmd);
    uint8_t status = 0xff;
    for (unsigned i = 0; i <= size; ++i) {
        if (i < size) {
            while (!__HAL_SPI_GET_FLAG(spi, SPI_FLAG_TXE))
                if (HAL_GetTick() - start >= SPI_TIMEOUT_MS) goto done;
            LL_SPI_TransmitData8(spi->Instance, tx ? tx[i] : NO_OPERATION);
        }
        while (!__HAL_SPI_GET_FLAG(spi, SPI_FLAG_RXNE))
            if (HAL_GetTick() - start >= SPI_TIMEOUT_MS) goto done;
        const uint8_t value = LL_SPI_ReceiveData8(spi->Instance);
        if (!i) status = value;
        if (rx && (i || !size)) rx[i ? i - 1 : 0] = value;
    }
    while (__HAL_SPI_GET_FLAG(spi, SPI_FLAG_BSY))
        if (HAL_GetTick() - start >= SPI_TIMEOUT_MS) goto done;
    ok = status != 0xff;
done:
    HAL_GPIO_WritePin(radio->selectPort, radio->selectPin, GPIO_PIN_SET);
    return ok;
}

static bool writeReg(uint8_t reg, uint8_t value) {
    return command(WRITE_REGISTER | reg, &value, NULL, 1);
}

static bool enterRx(void) {
    enable(GPIO_PIN_RESET);
    if (!writeReg(STATUS, RX_DR | TX_DS | MAX_RT) ||
        !writeReg(CONFIG, CRC16 | POWER_UP | RECEIVE)) return false;
    enable(GPIO_PIN_SET);
    return true;
}

bool nrf24Listen(void) {
    rxPending = false;
    enable(GPIO_PIN_RESET);
    return command(FLUSH_TX, NULL, NULL, 0) && command(FLUSH_RX, NULL, NULL, 0) && enterRx();
}

bool initNrf24(const Nrf24Config* config) {
    radio = config;
    enable(GPIO_PIN_RESET);
    uint8_t channel, setup, rate;
    switch (config->rateKbps) {
    case 2000: rate = 1u << 3; break; // RF_DR_HIGH
    case 1000: rate = 0; break;
    case 250:  rate = 1u << 5; break; // RF_DR_LOW
    default: return false;
    }
    const uint8_t rfSetup = rate | 0x06; // 0 dBm
    if (!writeReg(EN_AA, 0) || !writeReg(EN_RXADDR, 1) || !writeReg(SETUP_AW, 3) ||
        !writeReg(SETUP_RETR, 0) || !writeReg(RF_CH, config->channel) ||
        !command(RF_CH, NULL, &channel, 1) || channel != config->channel ||
        !writeReg(RF_SETUP, rfSetup) || !command(RF_SETUP, NULL, &setup, 1) ||
        (setup & 0x2e) != rfSetup ||
        !command(WRITE_REGISTER | RX_ADDR_P0, config->address, NULL, 5) ||
        !command(WRITE_REGISTER | TX_ADDR, config->address, NULL, 5) ||
        !writeReg(RX_PW_P0, 32) || !nrf24Listen()) return false;
    HAL_Delay(2); // power-down to standby
    return true;
}

bool nrf24Transmit(const uint8_t payload[32]) {
    enable(GPIO_PIN_RESET);
    if (!writeReg(CONFIG, CRC16 | POWER_UP) ||
        !command(WRITE_PAYLOAD, payload, NULL, 32)) return false;
    // Keep CE high while more packets are queued in this turn.
    enable(GPIO_PIN_SET);
    return true;
}

bool nrf24TxSpace(bool* available, bool* empty) {
    uint8_t fifo;
    if (!command(FIFO_STATUS, NULL, &fifo, 1)) return false;
    *empty = fifo & FIFO_TX_EMPTY;
    *available = !(fifo & FIFO_TX_FULL);
    return true;
}

bool nrf24Append(const uint8_t payload[32]) {
    return command(WRITE_PAYLOAD, payload, NULL, 32);
}

Nrf24Event pollNrf24(uint8_t payload[32]) {
    if (!rxPending && HAL_GPIO_ReadPin(radio->irqPort, radio->irqPin)) return NRF_IDLE;
    uint8_t status;
    if (!command(NO_OPERATION, NULL, &status, 0)) return NRF_FAILURE;
    if (status & MAX_RT) return NRF_FAILURE;
    // IRQ bits can coalesce. Clear before sampling FIFO state so an
    // arrival after the sample still raises the next interrupt.
    uint8_t fifo;
    if (status & TX_DS) {
        if (!writeReg(STATUS, TX_DS) || !command(FIFO_STATUS, NULL, &fifo, 1))
            return NRF_FAILURE;
        if (!(fifo & FIFO_TX_EMPTY)) return NRF_IDLE;
        return enterRx() ? NRF_SENT : NRF_FAILURE;
    }
    if (rxPending || (status & RX_DR)) {
        if (!writeReg(STATUS, RX_DR) || !command(READ_PAYLOAD, NULL, payload, 32) ||
            !command(FIFO_STATUS, NULL, &fifo, 1)) return NRF_FAILURE;
        rxPending = !(fifo & FIFO_RX_EMPTY);
        return NRF_RECEIVED;
    }
    return NRF_IDLE;
}
#endif
