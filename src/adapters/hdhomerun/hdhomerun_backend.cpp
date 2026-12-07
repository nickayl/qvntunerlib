#include "adapters/hdhomerun/hdhomerun_backend.hpp"

#include <algorithm>
#include <utility>
#include <spdlog/spdlog.h>

namespace qvn::adapters {

namespace {

/// @brief Lists currently discoverable tuners of the configured device.
class HdHomeRunInventory final : public application::DeviceInventory {
public:
    explicit HdHomeRunInventory(std::string source) : source_(std::move(source)) {}

    [[nodiscard]] std::expected<std::vector<application::TunerDevice>, application::TunerError> list() const override
    {
        const auto count = HdHomeRunSession::count(source_);
        std::vector<application::TunerDevice> devices;
        for (std::size_t index = 0; index < count; ++index) {
            devices.push_back({"HDHomeRun " + std::to_string(index), source_, {}});
        }
        return devices;
    }

private:
    std::string source_;
};

} // namespace

HdHomeRunBackend::HdHomeRunBackend(application::BackendRequest request)
    : request_(std::move(request)), count_(std::max(std::size_t{1}, HdHomeRunSession::count(request_.source)))
{
    if (!request_.decoding) {
        SPDLOG_WARN("The build has no multiplex decoder for HDHomeRun reception.");
    }
}

std::size_t HdHomeRunBackend::tuners() const { return count_; }

std::unique_ptr<application::Tuner> HdHomeRunBackend::tuner(std::size_t index) const
{
    return std::make_unique<HdHomeRunNetworkTuner>(request_, index);
}

std::unique_ptr<application::ReceptionFactory> HdHomeRunBackend::reception(application::GuideStore& events, application::SignalBoard& signal) const
{
    return std::make_unique<PacketInputReception<HdHomeRunSession>>(request_, events, signal);
}

std::unique_ptr<application::DeviceInventory> HdHomeRunBackend::inventory() const
{
    return std::make_unique<HdHomeRunInventory>(request_.source);
}

} // namespace qvn::adapters
