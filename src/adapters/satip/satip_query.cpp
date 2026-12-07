#include "adapters/satip/satip_query.hpp"

#include <array>
#include <algorithm>
#include <format>

namespace qvn::adapters {

namespace {

using application::TunerError;

[[nodiscard]] std::string trim_fraction(std::string value)
{
    while (value.back() == '0') {
        value.pop_back();
    }
    if (value.back() == '.') {
        value.pop_back();
    }
    return value;
}

} // namespace

std::string SatIpQuery::frequency(domain::Frequency value) const
{
    const auto hertz = value.hertz();
    return trim_fraction(std::format("{}.{:06}", hertz / 1'000'000, hertz % 1'000'000));
}

std::string SatIpQuery::symbols(std::uint32_t value) const
{
    return trim_fraction(std::format("{}.{:03}", value / 1000, value % 1000));
}

std::expected<std::string, TunerError> SatIpQuery::visit(const domain::TerrestrialMultiplex& multiplex)
{
    constexpr std::array<std::uint32_t, 6> widths{1'712'000, 5'000'000, 6'000'000, 7'000'000, 8'000'000, 10'000'000};
    if (!std::ranges::contains(widths, multiplex.bandwidth_hertz())) {
        return std::unexpected(TunerError::failed);
    }
    const auto width = trim_fraction(std::format("{}.{:06}", multiplex.bandwidth_hertz() / 1'000'000, multiplex.bandwidth_hertz() % 1'000'000));
    std::string query = std::format("freq={}&bw={}&msys={}", frequency(multiplex.frequency()), width,
        multiplex.generation() == domain::TerrestrialGeneration::second ? "dvbt2" : "dvbt");
    if (const auto plp = multiplex.plp()) {
        query += std::format("&plp={}", static_cast<unsigned>(plp->value()));
    }
    return query + "&pids=all";
}

std::expected<std::string, TunerError> SatIpQuery::visit(const domain::CableMultiplex& multiplex)
{
    if (multiplex.symbol_rate() == 0) {
        return std::unexpected(TunerError::failed);
    }
    return std::format("freq={}&msys=dvbc&sr={}&pids=all", frequency(multiplex.frequency()), symbols(multiplex.symbol_rate()));
}

std::expected<std::string, TunerError> SatIpQuery::visit(const domain::SatelliteMultiplex& multiplex)
{
    if (multiplex.symbol_rate() == 0) {
        return std::unexpected(TunerError::failed);
    }
    char polarisation{};
    switch (multiplex.polarisation()) {
    case domain::Polarisation::horizontal: polarisation = 'h'; break;
    case domain::Polarisation::vertical: polarisation = 'v'; break;
    case domain::Polarisation::left: polarisation = 'l'; break;
    case domain::Polarisation::right: polarisation = 'r'; break;
    }
    std::string query = std::format("src=1&freq={}&pol={}&msys={}&sr={}", frequency(multiplex.frequency()), polarisation,
        multiplex.second_generation() ? "dvbs2" : "dvbs", symbols(multiplex.symbol_rate()));
    if (!multiplex.second_generation()) {
        query += "&ro=0.35&mtype=qpsk&plts=off";
    }
    return query + "&pids=all";
}

std::expected<std::string, TunerError> SatIpQuery::visit(const domain::AtscMultiplex&)
{
    return std::unexpected(TunerError::failed);
}

} // namespace qvn::adapters
