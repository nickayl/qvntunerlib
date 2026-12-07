#include "delivery/satip_tuning.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <format>

namespace qvn::delivery {
namespace {

[[nodiscard]] std::optional<std::uint64_t> decimal(std::string_view value, unsigned digits)
{
    const auto dot = value.find('.');
    const auto whole = value.substr(0, dot);
    const auto fraction = dot == value.npos ? std::string_view{} : value.substr(dot + 1);
    if (whole.empty() || whole.size() > 10 || fraction.size() > digits || (dot != value.npos && fraction.empty())) {
        return std::nullopt;
    }
    std::uint64_t number = 0;
    const auto integral = std::from_chars(whole.data(), whole.data() + whole.size(), number);
    if (integral.ec != std::errc{} || integral.ptr != whole.data() + whole.size()) {
        return std::nullopt;
    }
    for (unsigned i = 0; i < digits; ++i) {
        if (i < fraction.size() && (fraction[i] < '0' || fraction[i] > '9')) {
            return std::nullopt;
        }
        number = number * 10 + (i < fraction.size() ? static_cast<unsigned>(fraction[i] - '0') : 0u);
    }
    return number;
}

} // namespace

std::optional<SatIpPids> SatIpPids::read(std::string_view text)
{
    SatIpPids result;
    if (text == "all") {
        result.selected_.set();
        return result;
    }
    if (text == "none") {
        return result;
    }
    for (unsigned count = 0; count < 32 && !text.empty(); ++count) {
        const auto separator = text.find(',');
        const auto number = decimal(text.substr(0, separator), 0);
        if (!number || *number >= result.selected_.size() || result.selected_.test(static_cast<std::size_t>(*number))) {
            return std::nullopt;
        }
        result.selected_.set(static_cast<std::size_t>(*number));
        if (separator == text.npos) {
            return result;
        }
        text.remove_prefix(separator + 1);
    }
    return std::nullopt;
}

bool SatIpPids::keeps(std::span<const std::uint8_t, 188> packet) const noexcept
{
    return packet[0] == 0x47 && selected_.test(static_cast<std::size_t>((packet[1] & 0x1Fu) * 256u + packet[2]));
}

std::optional<SatIpTuning> SatIpTuning::read(std::string_view query)
{
    if (query.empty() || query.size() > 1024) {
        return std::nullopt;
    }
    std::map<std::string_view, std::string_view> fields;
    while (!query.empty()) {
        const auto end = query.find('&');
        const auto pair = query.substr(0, end);
        const auto equals = pair.find('=');
        if (equals == pair.npos || equals == 0 || equals + 1 == pair.size() ||
            !fields.emplace(pair.substr(0, equals), pair.substr(equals + 1)).second) {
            return std::nullopt;
        }
        if (end == query.npos) {
            break;
        }
        query.remove_prefix(end + 1);
        if (query.empty()) {
            return std::nullopt;
        }
    }
    for (const auto& [key, value] : fields) {
        static_cast<void>(value);
        if (key != "msys" && key != "freq" && key != "bw" && key != "sr" && key != "plp" && key != "pids") {
            return std::nullopt;
        }
    }
    const auto freq = decimal(fields["freq"], 6);
    const auto pids = SatIpPids::read(fields["pids"]);
    if (!freq || !pids) {
        return std::nullopt;
    }
    const auto frequency = domain::Frequency::from_hertz(*freq);
    if (!frequency || *freq > 1'002'000'000) {
        return std::nullopt;
    }
    const auto system = fields["msys"];
    if (system == "dvbt" || system == "dvbt2") {
        if (fields.contains("sr")) {
            return std::nullopt;
        }
        const auto width = decimal(fields["bw"], 6);
        constexpr std::array<std::uint64_t, 6> widths{1'712'000, 5'000'000, 6'000'000, 7'000'000, 8'000'000, 10'000'000};
        if (!width || !std::ranges::contains(widths, *width)) {
            return std::nullopt;
        }
        std::optional<domain::Plp> pipe;
        if (fields.contains("plp")) {
            const auto value = decimal(fields["plp"], 0);
            if (system != "dvbt2" || !value || *value > 255) {
                return std::nullopt;
            }
            pipe = *domain::Plp::from(static_cast<int>(*value));
        }
        return SatIpTuning{std::make_unique<domain::TerrestrialMultiplex>(*frequency, static_cast<std::uint32_t>(*width), pipe,
            system == "dvbt2" ? domain::TerrestrialGeneration::second : domain::TerrestrialGeneration::first), *pids,
            {"1.1", std::format("{},{},{},,,,,{},,", fields["freq"], fields["bw"], system, fields["plp"]), std::string(fields["pids"])}};
    }
    if (system == "dvbc" && !fields.contains("bw") && !fields.contains("plp")) {
        const auto symbols = decimal(fields["sr"], 3);
        if (symbols && *symbols > 0 && *symbols <= 20'000'000) {
            return SatIpTuning{std::make_unique<domain::CableMultiplex>(*frequency, static_cast<std::uint32_t>(*symbols)), *pids,
                {"1.2", std::format("{},,dvbc,,{},,,,", fields["freq"], fields["sr"]), std::string(fields["pids"])}};
        }
    }
    return std::nullopt;
}

} // namespace qvn::delivery
