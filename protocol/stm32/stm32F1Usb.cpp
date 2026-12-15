#include "project.h"
#ifdef USE_SPI_MASTER
#include "stm32F1Usb.hpp"
#include "usbd_cdc_if.h"
#include "Libraries/myAssert.h"

extern USBD_HandleTypeDef hUsbDeviceFS;

extern "C" void usbRxCallback(const uint8_t* data, uint32_t size) {
    daemonItf.receive(data, size);
}

extern "C" void usbCdcReset() {
    daemonItf.reset();
}

void DaemonUsbInterface::reset() {
    microbus::detail::InterruptGuard guard;
    rx_.reset();
    first_ = next_ = 0;
    remaining_ = 0;
    pending_ = nullptr;
}

uint8_t* DaemonUsbInterface::allocateTxPacket() {
    return fp::circularBufferFull(first_, next_, MAX_USB_TX_PACKETS) ? nullptr : tx_[next_];
}

void DaemonUsbInterface::submitTxPacket(uint8_t, uint16_t size) {
    sizes_[next_] = size;
    next_ = fp::incrAndWrap(next_, 1, MAX_USB_TX_PACKETS);
}

uint8_t* DaemonUsbInterface::peekRxPacket(uint16_t& size, uint8_t& source) {
    source = 0;
    return rx_.peek(size);
}

void DaemonUsbInterface::receive(const uint8_t* data, uint16_t size) {
    // CDC has already accepted these bytes. Do not rearm the endpoint
    // until even the last partial frame has been copied out of its buffer.
    if (pending_) {
        ++dropped;
        softAssert(false, "CDC OUT buffer reused");
        return;
    }
    pending_ = data;
    remaining_ = size;
    drainOut();
    if (pending_) ++pauses;
}

void DaemonUsbInterface::drainOut() {
    const auto consumed = rx_.push(pending_, remaining_);
    pending_ += consumed;
    remaining_ -= consumed;
    if (remaining_) return; // OUT stays NAKed. The host retries automatically.
    if (USBD_CDC_ReceivePacket(&hUsbDeviceFS) == USBD_OK) pending_ = nullptr;
}

void DaemonUsbInterface::service() {
    // TIM2 (priority 4) can preempt USB (5), never the reverse. Do not
    // re-enter the CDC driver or touch its pending transfer mid-callback.
    if (NVIC_GetActive(USB_LP_CAN1_RX0_IRQn) ||
        hUsbDeviceFS.dev_state != USBD_STATE_CONFIGURED || !hUsbDeviceFS.pClassData) return;
    if (pending_) drainOut();
    if (first_ != next_ && CDC_Transmit_FS(tx_[first_], sizes_[first_]) == USBD_OK)
        first_ = fp::incrAndWrap(first_, 1, MAX_USB_TX_PACKETS);
}
#endif
