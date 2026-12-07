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
    constexpr std::array choices{
        std::pair{"h", domain::Polarisation::horizontal}, std::pair{"H", domain::Polarisation::horizontal},
        std::pair{"v", domain::Polarisation::vertical}, std::pair{"V", domain::Polarisation::vertical},
        std::pair{"l", domain::Polarisation::left}, std::pair{"L", domain::Polarisation::left},
        std::pair{"r", domain::Polarisation::right}, std::pair{"R", domain::Polarisation::right},
    };
    const auto found = std::ranges::find(choices, text, &decltype(choices)::value_type::first);
    if (found == choices.end()) { return std::unexpected(CarrierError::syntax); }
    return found->second;
}

/// @brief Parses a named delivery system's fields.
class CarrierParser {
public:
    virtual ~CarrierParser() = default;
    /// @brief Parses a carrier.
    /// @param carrier The validated carrier frequency.
    /// @param fields The nonempty fields including kind and frequency.
    /// @return The multiplex or its grammar error.
    [[nodiscard]] virtual std::expected<std::shared_ptr<const domain::Multiplex>, CarrierError> parse(
        domain::Frequency carrier, std::span<const std::string_view> fields) const = 0;
};

/// @brief Parses terrestrial carriers of one generation.
class TerrestrialParser final : public CarrierParser {
public:
    /// @brief Sets the delivery generation.
    /// @param generation The terrestrial generation.
    explicit TerrestrialParser(domain::TerrestrialGeneration generation) : generation_(generation) {}
    /// @inheritdoc
    [[nodiscard]] std::expected<std::shared_ptr<const domain::Multiplex>, CarrierError> parse(
        domain::Frequency carrier, std::span<const std::string_view> fields) const override
    {
        if (fields.size() > 4) { return std::unexpected(CarrierError::syntax); }
        std::uint32_t bandwidth = 8'000'000;
        if (fields.size() >= 3) {
            const auto parsed = integer<std::uint32_t>(fields[2]);
            if (!parsed) { return std::unexpected(parsed.error()); }
            constexpr std::array supported{1'712'000u, 5'000'000u, 6'000'000u, 7'000'000u, 8'000'000u, 10'000'000u};
            if (std::ranges::find(supported, *parsed) == supported.end()) { return std::unexpected(CarrierError::range); }
            bandwidth = *parsed;
        }
        std::optional<domain::Plp> pipe;
        if (fields.size() == 4) {
            const auto parsed = integer<int>(fields[3]);
            if (!parsed) { return std::unexpected(parsed.error()); }
            const auto selected = domain::Plp::from(*parsed);
            if (!selected) { return std::unexpected(CarrierError::range); }
            pipe = *selected;
        }
        return std::shared_ptr<const domain::Multiplex>(std::make_shared<domain::TerrestrialMultiplex>(carrier, bandwidth, pipe, generation_));
    }
private:
    domain::TerrestrialGeneration generation_;
};

/// @brief Parses cable carriers.
class CableParser final : public CarrierParser {
public:
    /// @inheritdoc
    [[nodiscard]] std::expected<std::shared_ptr<const domain::Multiplex>, CarrierError> parse(
        domain::Frequency carrier, std::span<const std::string_view> fields) const override
    {
        if (fields.size() != 3) { return std::unexpected(CarrierError::syntax); }
        const auto symbols = symbol_rate(fields[2]);
        if (!symbols) { return std::unexpected(symbols.error()); }
        return std::shared_ptr<const domain::Multiplex>(std::make_shared<domain::CableMultiplex>(carrier, *symbols));
    }
};

/// @brief Parses satellite carriers.
class SatelliteParser final : public CarrierParser {
public:
    /// @inheritdoc
    [[nodiscard]] std::expected<std::shared_ptr<const domain::Multiplex>, CarrierError> parse(
        domain::Frequency carrier, std::span<const std::string_view> fields) const override
    {
        if (fields.size() != 4 && (fields.size() != 5 || fields[4] != "2")) { return std::unexpected(CarrierError::syntax); }
        const auto pol = polarisation(fields[2]);
        if (!pol) { return std::unexpected(pol.error()); }
        const auto symbols = symbol_rate(fields[3]);
        if (!symbols) { return std::unexpected(symbols.error()); }
        return std::shared_ptr<const domain::Multiplex>(std::make_shared<domain::SatelliteMultiplex>(carrier, *pol, *symbols, fields.size() == 5));
    }
};

/// @brief Parses ATSC carriers.
class AtscParser final : public CarrierParser {
public:
    /// @inheritdoc
    [[nodiscard]] std::expected<std::shared_ptr<const domain::Multiplex>, CarrierError> parse(
        domain::Frequency carrier, std::span<const std::string_view> fields) const override
    {
        if (fields.size() != 2) { return std::unexpected(CarrierError::syntax); }
        return std::shared_ptr<const domain::Multiplex>(std::make_shared<domain::AtscMultiplex>(carrier));
    }
};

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
    const TerrestrialParser terrestrial(domain::TerrestrialGeneration::first);
    const TerrestrialParser terrestrial_second(domain::TerrestrialGeneration::second);
    const CableParser cable;
    const SatelliteParser satellite;
    const AtscParser atsc;
    const std::array<std::pair<std::string_view, const CarrierParser*>, 5> parsers{{
        {"t", &terrestrial}, {"t2", &terrestrial_second}, {"c", &cable}, {"s", &satellite}, {"a", &atsc},
    }};
    const auto found = std::ranges::find(parsers, fields[0], &decltype(parsers)::value_type::first);
    if (found == parsers.end()) { return std::unexpected(CarrierError::unknown_kind); }
    const auto carrier = frequency(fields[1]);
    if (!carrier) { return std::unexpected(carrier.error()); }
    const auto parsed = found->second->parse(*carrier, std::span(fields).first(count));
    if (!parsed) { return std::unexpected(parsed.error()); }
    return CarrierGrammar(*parsed);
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
