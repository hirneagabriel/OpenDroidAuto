#pragma once

#include <unordered_map>
#include <memory>
#include <mutex>
#include <boost/asio.hpp>
#include <usb/IUSBEndpoint.hpp>
#include "LibUsbDevice.h"


namespace aasdk
{
namespace usb
{

class LibUsbEndpoint: public IUSBEndpoint, public std::enable_shared_from_this<LibUsbEndpoint>, boost::noncopyable
{
public:
    LibUsbEndpoint(LibUsbDevice::Pointer libUsbDevice, aasdk::io::ioService& ioService, const libusb_endpoint_descriptor* endpoint);

    void controlTransfer(common::DataBuffer buffer, uint32_t timeout, Promise::Pointer promise) override;
    void bulkTransfer(common::DataBuffer buffer, uint32_t timeout, Promise::Pointer promise) override;
    void interruptTransfer(common::DataBuffer buffer, uint32_t timeout, Promise::Pointer promise) override;
    uint8_t getAddress() override;
    void cancelTransfers() override;

private:
    struct PendingTransfer {
        Promise::Pointer promise;
        // libusb calls transferHandler() on its own event thread with a raw pointer to us, possibly after the
        // AOAPDevice that owned us was destroyed (cancelled transfers complete later); this keeps us alive until
        // the last one has. transferHandler() always erases the entry, which breaks the cycle.
        std::shared_ptr<LibUsbEndpoint> self;
    };
    typedef std::unordered_map<libusb_transfer*, PendingTransfer> Transfers;

    void transfer(libusb_transfer *transfer, Promise::Pointer promise);
    static void transferHandler(libusb_transfer *transfer);

    LibUsbDevice::Pointer libUsbDevice_;
    aasdk::io::strand strand_;
    uint8_t endpointAddress_;
    // reached from the strand (submit), libusb's event thread (completion) and the session's stop thread (cancel)
    std::mutex transfersMutex_;
    Transfers transfers_;
    // set by cancelTransfers(), which only the session teardown calls: the session's io_service is deleted right
    // after, so late results must not be posted to it, and nothing new may be submitted
    bool stopped_ = false;
};

}
}
