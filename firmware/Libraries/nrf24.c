// Fixed-size nRF24L01 packets. Microbus owns retries and acknowledgements.
#include "nrf24.h"
#ifdef ENABLE_WIRELESS_MODULE
#include <string.h>

enum {
    WRITE_REGISTER = 0x20, READ_PAYLOAD = 0x61, WRITE_PAYLOAD = 0xa0,
    FLUSH_TX = 0xe1, FLUSH_RX = 0xe2, NO_OPERATION = 0xff,
    CONFIG = 0, EN_AA = 1, EN_RXADDR = 2, SETUP_AW = 3, SETUP_RETR = 4,
    RF_CH = 5, RF_SETUP = 6, STATUS = 7, RX_ADDR_P0 = 10, TX_ADDR = 16, RX_PW_P0 = 17,
    RX_DR = 0x40, TX_DS = 0x20, MAX_RT = 0x10,
    CRC16 = 0x0c, POWER_UP = 2, RECEIVE = 1,
    SPI_TIMEOUT_MS = 2
};

static const Nrf24Config* radio;

static void enable(GPIO_PinState state) {
    HAL_GPIO_WritePin(radio->enablePort, radio->enablePin, state);
}

static bool command(uint8_t cmd, const uint8_t* tx, uint8_t* rx, unsigned size) {
    uint8_t request[33], response[33];
    request[0] = cmd;
    if (tx) memcpy(request + 1, tx, size);
    else memset(request + 1, NO_OPERATION, size);

    HAL_GPIO_WritePin(radio->selectPort, radio->selectPin, GPIO_PIN_RESET);
    HAL_StatusTypeDef result = HAL_SPI_TransmitReceive(radio->spi, request, response,
                                                       size + 1, SPI_TIMEOUT_MS);
    HAL_GPIO_WritePin(radio->selectPort, radio->selectPin, GPIO_PIN_SET);
    if (result != HAL_OK || response[0] == 0xff) return false;
    if (rx) {
        if (size) memcpy(rx, response + 1, size);
        else *rx = response[0];
    }
    return true;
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
    enable(GPIO_PIN_RESET);
    return command(FLUSH_TX, NULL, NULL, 0) && command(FLUSH_RX, NULL, NULL, 0) && enterRx();
}

bool initNrf24(const Nrf24Config* config) {
    radio = config;
    enable(GPIO_PIN_RESET);
    uint8_t channel;
    if (!writeReg(EN_AA, 0) || !writeReg(EN_RXADDR, 1) || !writeReg(SETUP_AW, 3) ||
        !writeReg(SETUP_RETR, 0) || !writeReg(RF_CH, config->channel) ||
        !command(RF_CH, NULL, &channel, 1) || channel != config->channel ||
        !writeReg(RF_SETUP, 0x06) || // 1 Mbit/s, 0 dBm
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
    // One payload only. TX_DS returns us to RX, or the slot deadline flushes TX.
    enable(GPIO_PIN_SET);
    return true;
}

Nrf24Event pollNrf24(uint8_t payload[32]) {
    if (HAL_GPIO_ReadPin(radio->irqPort, radio->irqPin)) return NRF_IDLE;
    uint8_t status;
    if (!command(NO_OPERATION, NULL, &status, 0)) return NRF_FAILURE;
    if (status & MAX_RT) return NRF_FAILURE;
    if (status & TX_DS) return enterRx() ? NRF_SENT : NRF_FAILURE;
    if (status & RX_DR) {
        if (!command(READ_PAYLOAD, NULL, payload, 32) || !writeReg(STATUS, RX_DR))
            return NRF_FAILURE;
        return NRF_RECEIVED;
    }
    return NRF_IDLE;
}

bool nrf24PowerDown(void) {
    enable(GPIO_PIN_RESET);
    return writeReg(CONFIG, CRC16);
}
#endif
