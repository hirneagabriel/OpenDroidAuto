#include <error/Error.hpp>
#include <Log.h>
#include "LibUsbEndpoint.h"


namespace aasdk
{
namespace usb
{

LibUsbEndpoint::LibUsbEndpoint(LibUsbDevice::Pointer libUsbDevice, aasdk::io::ioService& ioService, const libusb_endpoint_descriptor* endpoint)
        : libUsbDevice_(libUsbDevice)
        , strand_(ioService)
        , endpointAddress_(endpoint->bEndpointAddress)
{
    if(Log::isVerbose()) Log_v("    Endpoint: \n");
    if(Log::isVerbose()) Log_v("        bEndpointAddress:    %02xh\n", endpoint->bEndpointAddress);
    if(Log::isVerbose()) Log_v("        bmAttributes:        %02xh\n", endpoint->bmAttributes);
    if(Log::isVerbose()) Log_v("        wMaxPacketSize:      %u\n", endpoint->wMaxPacketSize);
    if(Log::isVerbose()) Log_v("        bInterval:           %u\n", endpoint->bInterval);
    if(Log::isVerbose()) Log_v("        bRefresh:            %u\n", endpoint->bRefresh);
    if(Log::isVerbose()) Log_v("        bSynchAddress:       %u\n", endpoint->bSynchAddress);
}

void LibUsbEndpoint::controlTransfer(common::DataBuffer buffer, uint32_t timeout, Promise::Pointer promise) {
    if(endpointAddress_ != 0) {
        promise->reject(error::Error(error::ErrorCode::USB_INVALID_TRANSFER_METHOD));
    } else {
        auto* transfer = libusb_alloc_transfer(0);
        if(transfer == nullptr) {
            promise->reject(error::Error(error::ErrorCode::USB_TRANSFER_ALLOCATION));
        } else {
            libusb_fill_control_transfer(transfer, libUsbDevice_->handle(), buffer.data, reinterpret_cast<libusb_transfer_cb_fn>(&LibUsbEndpoint::transferHandler), this, timeout);
            this->transfer(transfer, std::move(promise));
        }
    }
}

void LibUsbEndpoint::interruptTransfer(common::DataBuffer buffer, uint32_t timeout, Promise::Pointer promise) {
    if(endpointAddress_ == 0) {
        promise->reject(error::Error(error::ErrorCode::USB_INVALID_TRANSFER_METHOD));
    } else {
        auto* transfer = libusb_alloc_transfer(0);
        if(transfer == nullptr) {
            promise->reject(error::Error(error::ErrorCode::USB_TRANSFER_ALLOCATION));
        } else {
            libusb_fill_interrupt_transfer(transfer, libUsbDevice_->handle(), endpointAddress_, buffer.data, buffer.size, reinterpret_cast<libusb_transfer_cb_fn>(&LibUsbEndpoint::transferHandler), this, timeout);
            this->transfer(transfer, std::move(promise));
        }
    }
}

void LibUsbEndpoint::bulkTransfer(common::DataBuffer buffer, uint32_t timeout, Promise::Pointer promise) {
    if(endpointAddress_ == 0) {
        promise->reject(error::Error(error::ErrorCode::USB_INVALID_TRANSFER_METHOD));
    } else {
        auto* transfer = libusb_alloc_transfer(0);
        if(transfer == nullptr) {
            Log_e("libusb_alloc_transfer error");
            promise->reject(error::Error(error::ErrorCode::USB_TRANSFER_ALLOCATION));
        } else {
            if (Log::isVerbose()) Log_v("libusb_fill_bulk_transfer %p", transfer);
            libusb_fill_bulk_transfer(transfer, libUsbDevice_->handle(), endpointAddress_, buffer.data, buffer.size, reinterpret_cast<libusb_transfer_cb_fn>(&LibUsbEndpoint::transferHandler), this, timeout);
            this->transfer(transfer, std::move(promise));
        }
    }
}

void LibUsbEndpoint::transfer(libusb_transfer *transfer, Promise::Pointer promise) {
    strand_->dispatch([this, self = shared_from_this(), transfer, promise = std::move(promise)]() mutable {
        if (Log::isVerbose()) Log_v("libusb_submit_transfer");
        // held across the submit: a completion that arrives at once waits in transferHandler() until it is listed
        std::unique_lock<std::mutex> lock(transfersMutex_);
        if (stopped_) {
            lock.unlock();
            if (Log::isDebug()) Log_d("endpoint stopped, transfer not submitted");
            libusb_free_transfer(transfer);
            promise->reject(error::Error(error::ErrorCode::OPERATION_ABORTED));
            return;
        }
        auto submitResult = libusb_submit_transfer(transfer);
        if (Log::isVerbose()) Log_v("libusb_submit_transfer %d", submitResult);

        if(submitResult == LIBUSB_SUCCESS) {
            transfers_.insert(std::make_pair(transfer, PendingTransfer{std::move(promise), std::move(self)}));
        } else {
            lock.unlock();
            promise->reject(error::Error(error::ErrorCode::USB_TRANSFER, submitResult));
            libusb_free_transfer(transfer);
        }
    });
}

uint8_t LibUsbEndpoint::getAddress()
{
    return endpointAddress_;
}

void LibUsbEndpoint::cancelTransfers()
{
    if (Log::isDebug()) Log_d("cancel transfers");
    std::lock_guard<std::mutex> lock(transfersMutex_);
    stopped_ = true;
    for(const auto& transfer : transfers_) {
        libusb_cancel_transfer(transfer.first);
    }
}

void LibUsbEndpoint::transferHandler(libusb_transfer *transfer) {
    if (Log::isVerbose()) Log_v("transferHandler %p", transfer);
    auto* endpoint = reinterpret_cast<LibUsbEndpoint*>(transfer->user_data);

    // Handled here on libusb's event thread, not posted to the strand: once the session's io_service is stopped a
    // posted handler never runs, so the transfer was never freed and, with the endpoint already gone, a late
    // completion touched freed memory. resolve()/reject() post to the promise's own strand, so this is safe.
    std::shared_ptr<LibUsbEndpoint> self; // keeps the endpoint alive to the end of this function
    // the lock is held until the promise is resolved: cancelTransfers() sets stopped_ under it, and USBTransport::stop()
    // resets the strands the promises post to only after cancelTransfers() returned, so a result is either posted
    // before the strands go or dropped, never posted into a strand being reset
    std::lock_guard<std::mutex> lock(endpoint->transfersMutex_);
    auto it = endpoint->transfers_.find(transfer);
    if(it == endpoint->transfers_.end()) {
        if (Log::isWarn()) Log_w("transfer not found in list");
        return;
    }
    Promise::Pointer promise = std::move(it->second.promise);
    self = std::move(it->second.self);
    // out of the list before it is freed, so cancelTransfers() can't touch it any more
    endpoint->transfers_.erase(it);

    const auto status = transfer->status;
    const auto actualLength = transfer->actual_length;
    libusb_free_transfer(transfer);

    if (endpoint->stopped_) {
        // the session is being torn down and its io_service may already be deleted: drop the result
        if (Log::isDebug()) Log_d("transfer finished after cancel (status %d), result dropped", status);
        return;
    }

    // resolve()/reject() only post to the promise's strand, they never run the handler here
    if(status == LIBUSB_TRANSFER_COMPLETED) {
        promise->resolve(actualLength);
    } else {
        auto error = status == LIBUSB_TRANSFER_CANCELLED ? error::Error(error::ErrorCode::OPERATION_ABORTED) : error::Error(error::ErrorCode::USB_TRANSFER, status);
        promise->reject(error);
    }
}

}
}
