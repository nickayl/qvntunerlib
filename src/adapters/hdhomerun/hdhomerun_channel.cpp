#include "adapters/hdhomerun/hdhomerun_channel.hpp"

#include <limits>

namespace qvn::adapters {

std::expected<std::string, application::TunerError> HdHomeRunChannel::automatic(domain::Frequency frequency) const
{
    if (frequency.hertz() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(application::TunerError::failed);
    }
    return "auto:" + std::to_string(frequency.hertz());
}

std::expected<std::string, application::TunerError> HdHomeRunChannel::visit(const domain::TerrestrialMultiplex& multiplex)
{
    const auto width = multiplex.bandwidth_hertz();
    if (multiplex.plp()) {
        return std::unexpected(application::TunerError::plp_unsupported);
    }
    if (width != 6'000'000 && width != 7'000'000 && width != 8'000'000) {
        return std::unexpected(application::TunerError::failed);
    }
    return automatic(multiplex.frequency());
}

std::expected<std::string, application::TunerError> HdHomeRunChannel::visit(const domain::CableMultiplex& multiplex)
{
    return automatic(multiplex.frequency());
}

std::expected<std::string, application::TunerError> HdHomeRunChannel::visit(const domain::SatelliteMultiplex&)
{
    return std::unexpected(application::TunerError::failed);
}

std::expected<std::string, application::TunerError> HdHomeRunChannel::visit(const domain::AtscMultiplex& multiplex)
{
    return automatic(multiplex.frequency());
}

} // namespace qvn::adapters
