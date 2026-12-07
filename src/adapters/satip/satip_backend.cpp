#include "adapters/satip/satip_backend.hpp"

#include <utility>

#include <spdlog/spdlog.h>

namespace qvn::adapters {

namespace {

/// @brief Lists the configured SAT>IP server when its RTSP endpoint answers.
class SatIpInventory final : public application::DeviceInventory {
public:
    explicit SatIpInventory(application::BackendRequest request) : request_(std::move(request)) {}

    std::expected<std::vector<application::TunerDevice>, application::TunerError> list() const override
    {
        SatIpSession session(request_.source, 0, request_.lock_wait);
        std::vector<application::TunerDevice> devices;
        if (session.present()) {
            devices.emplace_back();
            devices.back().name = "SAT>IP";
        }
        return devices;
    }

private:
    application::BackendRequest request_;
};

} // namespace

SatIpBackend::SatIpBackend(application::BackendRequest request) : request_(std::move(request))
{
    if (!request_.decoding) {
        SPDLOG_LOGGER_WARN(spdlog::default_logger(), "The build has no multiplex decoder for SAT>IP reception.");
    }
}

std::unique_ptr<application::Tuner> SatIpBackend::tuner(std::size_t index) const
{
    return std::make_unique<SatIpTuner>(request_, index);
}

std::unique_ptr<application::ReceptionFactory> SatIpBackend::reception(application::GuideStore& events, application::SignalBoard& signal) const
{
    return std::make_unique<PacketInputReception<SatIpSession>>(request_, events, signal);
}

std::unique_ptr<application::DeviceInventory> SatIpBackend::inventory() const
{
    return std::make_unique<SatIpInventory>(request_);
}

} // namespace qvn::adapters
