#pragma once

#include <optional>

#include "domain/multiplex.hpp"

namespace qvn::application {

/// @brief Identifies what a tuner is locked to: every service of it can be read at once.
struct MultiplexKey {
    /// @brief The carrier frequency.
    domain::Frequency frequency;
    /// @brief The pipe of a second-generation multiplex, or none.
    std::optional<domain::Plp> plp;
    /// @brief The polarisation of a satellite multiplex, or none elsewhere.
    std::optional<domain::Polarisation> polarisation{};

    /// @brief Compares two keys by carrier and pipe.
    [[nodiscard]] friend constexpr bool operator==(const MultiplexKey&, const MultiplexKey&) noexcept = default;
};

/// @brief Reads the key of a multiplex, whatever its delivery.
class MultiplexKeyReader final : private domain::MultiplexVisitor<MultiplexKey> {
public:
    /// @brief Reads the key a tuner locked to the multiplex is found by.
    /// @param multiplex The multiplex.
    /// @return Its carrier and, for a second-generation terrestrial multiplex, its pipe.
    [[nodiscard]] MultiplexKey read(const domain::Multiplex& multiplex) { return multiplex.accept(*this); }

private:
    MultiplexKey visit(const domain::TerrestrialMultiplex& multiplex) override
    {
        return MultiplexKey{multiplex.frequency(), multiplex.plp()};
    }

    MultiplexKey visit(const domain::CableMultiplex& multiplex) override { return MultiplexKey{multiplex.frequency(), std::nullopt}; }

    MultiplexKey visit(const domain::SatelliteMultiplex& multiplex) override
    {
        return MultiplexKey{multiplex.frequency(), std::nullopt, multiplex.polarisation()};
    }

    MultiplexKey visit(const domain::AtscMultiplex& multiplex) override { return MultiplexKey{multiplex.frequency(), std::nullopt}; }
};

} // namespace qvn::application
