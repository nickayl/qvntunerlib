#include "adapters/tsduck/tsduck_reception.hpp"

#include <utility>
#include <stdexcept>

#include "adapters/tsduck/tsduck_multiplex_stream.hpp"
#include "adapters/tsduck/tsduck_service_filter.hpp"

namespace qvn::adapters {

TsduckReception::TsduckReception(std::vector<std::string> devices, std::chrono::milliseconds lock_wait, application::GuideStore& events,
    application::SignalBoard& signal, std::shared_ptr<const TsduckPlatform> platform, std::shared_ptr<application::StreamDiagnostic> diagnostic)
    : devices_(std::move(devices)), lock_wait_(lock_wait), events_(events), signal_(signal), platform_(std::move(platform)), diagnostic_(std::move(diagnostic))
{
    if (!platform_) { throw std::invalid_argument("platform"); }
}

std::unique_ptr<application::MultiplexStream> TsduckReception::stream(std::size_t tuner, application::PacketFanOut& packets)
{
    return std::make_unique<TsduckMultiplexStream>(devices_.at(tuner), lock_wait_, packets, events_, signal_, tuner, platform_, diagnostic_);
}

std::unique_ptr<application::ServiceFilter> TsduckReception::filter(domain::ServiceId service)
{
    return std::make_unique<TsduckServiceFilter>(service);
}

} // namespace qvn::adapters
