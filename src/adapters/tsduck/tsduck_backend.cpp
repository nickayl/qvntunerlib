#include "adapters/tsduck/tsduck_backend.hpp"

#include <utility>
#include <vector>
#include <stdexcept>

#include "adapters/tsduck/ts_file_reception.hpp"
#include "adapters/tsduck/ts_file_tuner.hpp"
#include "adapters/tsduck/tsduck_device_inventory.hpp"
#include "adapters/tsduck/tsduck_reception.hpp"
#include "adapters/tsduck/tsduck_tuner.hpp"

namespace qvn::adapters {

TsduckBackend::TsduckBackend(application::BackendRequest request, std::shared_ptr<const TsduckPlatform> platform)
    : request_(std::move(request)), platform_(std::move(platform))
{
    if (!platform_) { throw std::invalid_argument("platform"); }
}

std::unique_ptr<application::Tuner> TsduckBackend::tuner(std::size_t) const
{
    return std::make_unique<TsduckTuner>(request_.source, request_.lock_wait, platform_);
}

std::unique_ptr<application::ReceptionFactory> TsduckBackend::reception(application::GuideStore& events,
    application::SignalBoard& signal) const
{
    return std::make_unique<TsduckReception>(std::vector<std::string>{request_.source}, request_.lock_wait, events, signal, platform_, request_.stream_diagnostic);
}

std::unique_ptr<application::DeviceInventory> TsduckBackend::inventory() const
{
    return std::make_unique<TsduckDeviceInventory>(platform_);
}

TsFileBackend::TsFileBackend(application::BackendRequest request) : request_(std::move(request)) {}

std::unique_ptr<application::Tuner> TsFileBackend::tuner(std::size_t) const
{
    return std::make_unique<TsFileTuner>(request_.source);
}

std::unique_ptr<application::ReceptionFactory> TsFileBackend::reception(application::GuideStore& events,
    application::SignalBoard& signal) const
{
    return std::make_unique<TsFileReception>(request_.source, events, signal, request_.stream_diagnostic);
}

std::unique_ptr<application::DeviceInventory> TsFileBackend::inventory() const
{
    return std::make_unique<TsFileInventory>();
}

} // namespace qvn::adapters
