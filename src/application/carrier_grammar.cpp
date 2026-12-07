#include "application/carrier_grammar.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <system_error>
#include <utility>

#include "application/multiplex_key.hpp"

namespace qvn::application {

namespace {

template <typename Integer>
std::expected<Integer, CarrierError> integer(std::string_view text)
{
    if (text.empty() || text.front() < '0' || text.front() > '9') {
        return std::unexpected(CarrierError::syntax);
    }
    Integer parsed{};
    const auto [last, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (error == std::errc::result_out_of_range) {
        return std::unexpected(CarrierError::range);
    }
    if (error != std::errc{} || last != text.data() + text.size()) {
        return std::unexpected(CarrierError::syntax);
    }
    return parsed;
}

std::expected<domain::Frequency, CarrierError> frequency(std::string_view text)
{
    const auto hertz = integer<std::uint64_t>(text);
    if (!hertz) { return std::unexpected(hertz.error()); }
    const auto found = domain::Frequency::from_hertz(*hertz);
    if (!found) { return std::unexpected(CarrierError::range); }
    return *found;
}

std::expected<std::uint32_t, CarrierError> symbol_rate(std::string_view text)
{
    const auto rate = integer<std::uint32_t>(text);
    if (!rate) { return std::unexpected(rate.error()); }
    if (*rate == 0) { return std::unexpected(CarrierError::range); }
    return *rate;
}

std::expected<domain::Polarisation, CarrierError> polarisation(std::string_view text)
{
    if (text == "h" || text == "H") { return domain::Polarisation::horizontal; }
    if (text == "v" || text == "V") { return domain::Polarisation::vertical; }
    if (text == "l" || text == "L") { return domain::Polarisation::left; }
    if (text == "r" || text == "R") { return domain::Polarisation::right; }
    return std::unexpected(CarrierError::syntax);
}

} // namespace

std::expected<CarrierGrammar, CarrierError> CarrierGrammar::parse(std::string_view text)
{
    if (text.empty() || text.size() > 128) {
        return std::unexpected(CarrierError::syntax);
    }
    if (text.find(':') == std::string_view::npos) {
        const auto carrier = frequency(text);
        if (!carrier) { return std::unexpected(carrier.error()); }
        return CarrierGrammar(std::make_shared<domain::TerrestrialMultiplex>(*carrier, 8'000'000, std::nullopt));
    }

    std::array<std::string_view, 5> fields{};
    std::size_t count = 0;
    for (;;) {
        if (count == fields.size()) { return std::unexpected(CarrierError::syntax); }
        const auto separator = text.find(':');
        fields[count++] = text.substr(0, separator);
        if (fields[count - 1].empty()) { return std::unexpected(CarrierError::syntax); }
        if (separator == std::string_view::npos) { break; }
        text.remove_prefix(separator + 1);
    }

    if (count < 2) { return std::unexpected(CarrierError::syntax); }
    const auto carrier = frequency(fields[1]);
    if (!carrier) { return std::unexpected(carrier.error()); }
    const auto kind = fields[0];
    if (kind == "t" || kind == "t2") {
        if (count > 4) { return std::unexpected(CarrierError::syntax); }
        std::uint32_t bandwidth = 8'000'000;
        if (count >= 3) {
            const auto parsed = integer<std::uint32_t>(fields[2]);
            if (!parsed) { return std::unexpected(parsed.error()); }
            constexpr std::array supported{1'712'000u, 5'000'000u, 6'000'000u, 7'000'000u, 8'000'000u, 10'000'000u};
            if (std::ranges::find(supported, *parsed) == supported.end()) {
                return std::unexpected(CarrierError::range);
            }
            bandwidth = *parsed;
        }
        std::optional<domain::Plp> pipe;
        if (count == 4) {
            const auto parsed = integer<int>(fields[3]);
            if (!parsed) { return std::unexpected(parsed.error()); }
            const auto selected = domain::Plp::from(*parsed);
            if (!selected) { return std::unexpected(CarrierError::range); }
            pipe = *selected;
        }
        return CarrierGrammar(std::make_shared<domain::TerrestrialMultiplex>(*carrier, bandwidth, pipe,
            kind == "t2" ? domain::TerrestrialGeneration::second : domain::TerrestrialGeneration::first));
    }
    if (kind == "c" && count == 3) {
        const auto symbols = symbol_rate(fields[2]);
        if (!symbols) { return std::unexpected(symbols.error()); }
        return CarrierGrammar(std::make_shared<domain::CableMultiplex>(*carrier, *symbols));
    }
    if (kind == "s" && (count == 4 || (count == 5 && fields[4] == "2"))) {
        const auto pol = polarisation(fields[2]);
        if (!pol) { return std::unexpected(pol.error()); }
        const auto symbols = symbol_rate(fields[3]);
        if (!symbols) { return std::unexpected(symbols.error()); }
        return CarrierGrammar(std::make_shared<domain::SatelliteMultiplex>(*carrier, *pol, *symbols, count == 5));
    }
    if (kind == "a" && count == 2) {
        return CarrierGrammar(std::make_shared<domain::AtscMultiplex>(*carrier));
    }
    return std::unexpected(CarrierError::syntax);
}

std::expected<ExplicitCarrierPlan, CarrierError> ExplicitCarrierPlan::parse(std::span<const std::string> entries)
{
    std::vector<std::shared_ptr<const domain::Multiplex>> carriers;
    std::vector<MultiplexKey> identities;
    MultiplexKeyReader reader;
    for (const auto& entry : entries) {
        const auto parsed = CarrierGrammar::parse(entry);
        if (!parsed) { return std::unexpected(parsed.error()); }
        auto carrier = parsed->multiplex();
        const auto identity = reader.read(*carrier);
        if (std::ranges::find(identities, identity) == identities.end()) {
            identities.push_back(identity);
            carriers.push_back(std::move(carrier));
        }
    }
    return ExplicitCarrierPlan(std::move(carriers));
}

std::vector<CarrierAlternatives> ExplicitCarrierPlan::groups() const
{
    std::vector<CarrierAlternatives> result;
    result.reserve(carriers_.size());
    for (const auto& each : carriers_) { result.emplace_back(each); }
    return result;
}

} // namespace qvn::application
