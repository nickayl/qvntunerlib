#pragma once

#include <optional>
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

    /// @brief Initializes an exact identity; the two-argument form denotes terrestrial reception.
    constexpr MultiplexKey(domain::Frequency carrier, std::optional<domain::Plp> pipe,
        std::optional<domain::Polarisation> pol = {}, MultiplexDelivery kind = MultiplexDelivery::dvb_t,
        std::uint32_t bandwidth = 8'000'000, std::uint32_t symbols = 0) noexcept
        : frequency(carrier), plp(pipe), polarisation(pol),
          delivery(pipe && kind == MultiplexDelivery::dvb_t ? MultiplexDelivery::dvb_t2 : kind),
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
            multiplex.bandwidth_hertz()};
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
        return {multiplex.frequency(), std::nullopt, std::nullopt, MultiplexDelivery::atsc, 0};
    }
};

} // namespace qvn::application
