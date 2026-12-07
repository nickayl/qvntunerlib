#pragma once

#include <expected>
#include <string>

#include "application/tuner.hpp"

namespace qvn::adapters {

/// @brief Encodes the known tuning fields of a multiplex in an SES SAT>IP query.
class SatIpQuery final : private domain::MultiplexVisitor<std::expected<std::string, application::TunerError>> {
public:
    /// @brief Encodes the carrier and requests the whole multiplex.
    /// @param multiplex The carrier.
    /// @return The query, or why the delivery cannot be represented.
    [[nodiscard]] std::expected<std::string, application::TunerError> encode(const domain::Multiplex& multiplex)
    {
        return multiplex.accept(*this);
    }

private:
    std::expected<std::string, application::TunerError> visit(const domain::TerrestrialMultiplex& multiplex) override;
    std::expected<std::string, application::TunerError> visit(const domain::CableMultiplex& multiplex) override;
    std::expected<std::string, application::TunerError> visit(const domain::SatelliteMultiplex& multiplex) override;
    std::expected<std::string, application::TunerError> visit(const domain::AtscMultiplex& multiplex) override;
    [[nodiscard]] std::string frequency(domain::Frequency value) const;
    [[nodiscard]] std::string symbols(std::uint32_t value) const;
};

} // namespace qvn::adapters
