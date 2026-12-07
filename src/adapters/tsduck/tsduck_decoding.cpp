#include "adapters/tsduck/tsduck_decoding.hpp"

#include "adapters/tsduck/ts_file_tuner.hpp"
#include "adapters/tsduck/tsduck_event_reader.hpp"
#include "adapters/tsduck/tsduck_service_filter.hpp"

namespace qvn::adapters {

std::expected<std::shared_ptr<TsduckDecoding>, std::string> TsduckDecoding::open()
{
    return std::shared_ptr<TsduckDecoding>(new TsduckDecoding());
}

std::unique_ptr<application::ServiceFilter> TsduckDecoding::filter(domain::ServiceId service) const
{
    return std::make_unique<TsduckServiceFilter>(service);
}

std::unique_ptr<application::EventReading> TsduckDecoding::events(application::GuideStore& events) const
{
    return std::make_unique<TsduckEventReader>(events, [] {
        return std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
    });
}

std::expected<std::vector<application::ScannedService>, application::TunerError>
TsduckDecoding::services(std::span<const std::uint8_t> packets) const
{
    return TsFileTuner::services(packets);
}

} // namespace qvn::adapters
