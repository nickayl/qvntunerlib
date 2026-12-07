#pragma once

#include <optional>
#include <string_view>
#include <tuple>

#include "domain/multiplex.hpp"

namespace qvn::application {

/// @brief Distinguishes the delivery systems that have different tuning parameters.
enum class MultiplexDelivery {
    /// @brief DVB-T.
    dvb_t,
    /// @brief DVB-T2.
    dvb_t2,
    /// @brief DVB-C.
    dvb_c,
    /// @brief DVB-S.
    dvb_s,
    /// @brief DVB-S2.
    dvb_s2,
    /// @brief ATSC.
    atsc,
};

/// @brief Gets the stable delivery-system code used by scan status.
[[nodiscard]] constexpr std::string_view code_of(MultiplexDelivery delivery) noexcept
{
    switch (delivery) {
    case MultiplexDelivery::dvb_t: return "dvb_t";
    case MultiplexDelivery::dvb_t2: return "dvb_t2";
    case MultiplexDelivery::dvb_c: return "dvb_c";
    case MultiplexDelivery::dvb_s: return "dvb_s";
    case MultiplexDelivery::dvb_s2: return "dvb_s2";
    case MultiplexDelivery::atsc: return "atsc";
    }
    return "unknown";
}

/// @brief Identifies the exact carrier a tuner locks to for sharing.
struct MultiplexKey {
    /// @brief Carrier frequency.
    domain::Frequency frequency;
    /// @brief Selected DVB-T2 pipe, if any.
    std::optional<domain::Plp> plp;
    /// @brief Satellite polarisation, if any.
    std::optional<domain::Polarisation> polarisation;
    /// @brief Delivery system including its generation.
    MultiplexDelivery delivery;
    /// @brief Terrestrial bandwidth (zero for other deliveries).
    std::uint32_t bandwidth_hertz;
    /// @brief Cable or satellite symbol rate (zero for other deliveries).
    std::uint32_t symbol_rate;

    /// @brief Initializes an exact identity from all tuning parameters.
    constexpr MultiplexKey(domain::Frequency carrier, std::optional<domain::Plp> pipe,
        std::optional<domain::Polarisation> pol, MultiplexDelivery kind,
        std::uint32_t bandwidth, std::uint32_t symbols) noexcept
        : frequency(carrier), plp(pipe), polarisation(pol),
          delivery(kind),
          bandwidth_hertz(bandwidth), symbol_rate(symbols) {}

    /// @brief Compares the complete tuning parameters, including generation and polarisation.
    [[nodiscard]] friend constexpr bool operator==(const MultiplexKey&, const MultiplexKey&) noexcept = default;

    /// @brief Orders complete tuning parameters consistently with equality.
    [[nodiscard]] friend constexpr auto operator<=>(const MultiplexKey& left, const MultiplexKey& right) noexcept
    {
        return std::tie(left.frequency, left.delivery, left.plp, left.polarisation, left.bandwidth_hertz, left.symbol_rate)
            <=> std::tie(right.frequency, right.delivery, right.plp, right.polarisation, right.bandwidth_hertz, right.symbol_rate);
    }
};

/// @brief Reads the complete tuning identity of any multiplex.
class MultiplexKeyReader final : private domain::MultiplexVisitor<MultiplexKey> {
public:
    /// @brief Reads the key used to share a tuner.
    /// @param multiplex The carrier.
    /// @return The exact tuning identity.
    [[nodiscard]] MultiplexKey read(const domain::Multiplex& multiplex) { return multiplex.accept(*this); }

private:
    MultiplexKey visit(const domain::TerrestrialMultiplex& multiplex) override
    {
        return {multiplex.frequency(), multiplex.plp(), std::nullopt,
            multiplex.generation() == domain::TerrestrialGeneration::second ? MultiplexDelivery::dvb_t2 : MultiplexDelivery::dvb_t,
            multiplex.bandwidth_hertz(), 0};
    }

    MultiplexKey visit(const domain::CableMultiplex& multiplex) override
    {
        return {multiplex.frequency(), std::nullopt, std::nullopt, MultiplexDelivery::dvb_c, 0, multiplex.symbol_rate()};
    }

    MultiplexKey visit(const domain::SatelliteMultiplex& multiplex) override
    {
        return {multiplex.frequency(), std::nullopt, multiplex.polarisation(),
            multiplex.second_generation() ? MultiplexDelivery::dvb_s2 : MultiplexDelivery::dvb_s, 0, multiplex.symbol_rate()};
    }

    MultiplexKey visit(const domain::AtscMultiplex& multiplex) override
    {
        return {multiplex.frequency(), std::nullopt, std::nullopt, MultiplexDelivery::atsc, 0, 0};
    }
};

} // namespace qvn::application
