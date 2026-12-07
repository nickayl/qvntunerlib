#include "adapters/usbhost/usbhost_backend.hpp"

#include <utility>
#include <spdlog/spdlog.h>

namespace qvn::adapters {

namespace {

class UsbHostInventory final : public application::DeviceInventory {
public:
    explicit UsbHostInventory(application::BackendRequest request) : request_(std::move(request)) {}

    std::expected<std::vector<application::TunerDevice>, application::TunerError> list() const override
    {
        UsbHostSession session(request_.source, 0, request_.lock_wait);
        if (auto device = session.device()) {
            return std::vector<application::TunerDevice>{*device};
        }
        return {};
    }

private:
    application::BackendRequest request_;
};

} // namespace

UsbHostBackend::UsbHostBackend(application::BackendRequest request) : request_(std::move(request))
{
#if defined(_WIN32)
    if (request_.source.empty()) {
        SPDLOG_LOGGER_INFO(spdlog::default_logger(), "The USB bridge has no Windows device without a configured socket.");
    }
#endif
    if (!request_.decoding) {
        SPDLOG_WARN("The build has no multiplex decoder for USB bridge reception.");
    }
}

std::unique_ptr<application::Tuner> UsbHostBackend::tuner(std::size_t index) const
{
    return std::make_unique<UsbHostTuner>(request_, index);
}

std::unique_ptr<application::ReceptionFactory> UsbHostBackend::reception(application::GuideStore& events, application::SignalBoard& signal) const
{
    return std::make_unique<PacketInputReception<UsbHostSession>>(request_, events, signal);
}

std::unique_ptr<application::DeviceInventory> UsbHostBackend::inventory() const
{
    return std::make_unique<UsbHostInventory>(request_);
}

} // namespace qvn::adapters
