#pragma once

#include <expected>
#include <string>

#include "domain/multiplex.hpp"
#include "application/tuner.hpp"

namespace qvn::adapters {

/// @brief Translates a carrier to the HDHomeRun automatic channel grammar.
class HdHomeRunChannel final : private domain::MultiplexVisitor<std::expected<std::string, application::TunerError>> {
public:
    /// @brief Encodes a carrier representable by the device.
    /// @param multiplex The carrier.
    /// @return The channel command, or the named refusal.
    [[nodiscard]] std::expected<std::string, application::TunerError> encode(const domain::Multiplex& multiplex) { return multiplex.accept(*this); }

private:
    [[nodiscard]] std::expected<std::string, application::TunerError> visit(const domain::TerrestrialMultiplex& multiplex) override;
    [[nodiscard]] std::expected<std::string, application::TunerError> visit(const domain::CableMultiplex& multiplex) override;
    [[nodiscard]] std::expected<std::string, application::TunerError> visit(const domain::SatelliteMultiplex& multiplex) override;
    [[nodiscard]] std::expected<std::string, application::TunerError> visit(const domain::AtscMultiplex& multiplex) override;
    [[nodiscard]] std::expected<std::string, application::TunerError> automatic(domain::Frequency frequency) const;
};

} // namespace qvn::adapters
