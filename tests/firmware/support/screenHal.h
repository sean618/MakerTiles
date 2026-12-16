#pragma once
inline DMA_HandleTypeDef displayDma;
inline bool stall;
inline unsigned transfers, aborts;
constexpr int HAL_SPI_STATE_READY = 0, HAL_DMA_STATE_BUSY = 1, HAL_SPI_ERROR_NONE = 0;
inline int HAL_SPI_GetState(SPI_HandleTypeDef*) { return HAL_SPI_STATE_READY; }
inline int HAL_DMA_GetState(DMA_HandleTypeDef* dma) {
    if (dma->busy) ++tick;
    return dma->busy;
}
inline int HAL_SPI_GetError(SPI_HandleTypeDef*) { return 0; }
inline HAL_StatusTypeDef HAL_SPI_Abort(SPI_HandleTypeDef* spi) {
    spi->hdmatx->busy = false;
    ++aborts;
    return HAL_OK;
}
inline HAL_StatusTypeDef HAL_SPI_Transmit(SPI_HandleTypeDef*, uint8_t*, unsigned, unsigned) {
    return HAL_OK;
}
inline HAL_StatusTypeDef HAL_SPI_Transmit_DMA(SPI_HandleTypeDef* spi, uint8_t*, unsigned) {
    ++transfers;
    spi->hdmatx->busy = stall;
    return HAL_OK;
}
