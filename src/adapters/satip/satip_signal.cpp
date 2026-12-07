#include "adapters/satip/satip_signal.hpp"

#include <array>
#include <charconv>
#include <string_view>

namespace qvn::adapters {

std::optional<application::SignalReading> SatIpSignal::read(std::uint32_t name, std::span<const std::uint8_t> payload) const
{
    if (name != 0x53455331u || payload.size() < 4 || payload[0] != 0 || payload[1] != 0) {
        return std::nullopt;
    }
    const auto length = std::size_t(payload[2]) * 256 + payload[3];
    if (length > payload.size() - 4 || length > 4096) {
        return std::nullopt;
    }
    const std::string_view text(reinterpret_cast<const char*>(payload.data() + 4), length);
    const auto tuner = text.find(";tuner=");
    if (!text.starts_with("ver=") || tuner == std::string_view::npos) {
        return std::nullopt;
    }
    auto fields = text.substr(tuner + 7);
    std::array<unsigned, 4> measures{};
    for (auto& number : measures) {
        const auto end = fields.find(',');
        if (end == std::string_view::npos) {
            return std::nullopt;
        }
        const auto value = fields.substr(0, end);
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) {
            return std::nullopt;
        }
        fields.remove_prefix(end + 1);
    }
    const auto [frontend, level, locked, quality] = measures;
    if (frontend == 0 || frontend > 65535 || level > 255 || locked > 1 || quality > 15) {
        return std::nullopt;
    }
    using application::SignalMeasure;
    using application::SignalUnit;
    return application::SignalReading{locked == 1, SignalMeasure{level, SignalUnit::counter}, std::nullopt,
        SignalMeasure{(quality * 100 + 7) / 15, SignalUnit::percent}};
}

} // namespace qvn::adapters
