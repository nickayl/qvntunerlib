#include "adapters/hdhomerun/hdhomerun_channel.hpp"

#include <limits>

namespace qvn::adapters {

std::optional<std::string> HdHomeRunChannel::automatic(domain::Frequency frequency) const
{
    if (frequency.hertz() > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }
    return "auto:" + std::to_string(frequency.hertz());
}

std::optional<std::string> HdHomeRunChannel::visit(const domain::TerrestrialMultiplex& multiplex)
{
    const auto width = multiplex.bandwidth_hertz();
    if (multiplex.plp() || (width != 6'000'000 && width != 7'000'000 && width != 8'000'000)) {
        return std::nullopt;
    }
    return automatic(multiplex.frequency());
}

std::optional<std::string> HdHomeRunChannel::visit(const domain::CableMultiplex& multiplex)
{
    return automatic(multiplex.frequency());
}

std::optional<std::string> HdHomeRunChannel::visit(const domain::SatelliteMultiplex&)
{
    return std::nullopt;
}

std::optional<std::string> HdHomeRunChannel::visit(const domain::AtscMultiplex& multiplex)
{
    return automatic(multiplex.frequency());
}

} // namespace qvn::adapters
