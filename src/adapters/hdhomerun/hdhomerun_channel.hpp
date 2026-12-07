#pragma once

#include <optional>
#include <string>

#include "domain/multiplex.hpp"

namespace qvn::adapters {

/// @brief Translates a carrier to the HDHomeRun automatic channel grammar.
class HdHomeRunChannel final : private domain::MultiplexVisitor<std::optional<std::string>> {
public:
    /// @brief Encodes a carrier representable by the device.
    /// @param multiplex The carrier.
    /// @return The channel command, or none for unsupported delivery or settings.
    [[nodiscard]] std::optional<std::string> encode(const domain::Multiplex& multiplex) { return multiplex.accept(*this); }

private:
    [[nodiscard]] std::optional<std::string> visit(const domain::TerrestrialMultiplex& multiplex) override;
    [[nodiscard]] std::optional<std::string> visit(const domain::CableMultiplex& multiplex) override;
    [[nodiscard]] std::optional<std::string> visit(const domain::SatelliteMultiplex& multiplex) override;
    [[nodiscard]] std::optional<std::string> visit(const domain::AtscMultiplex& multiplex) override;
    [[nodiscard]] std::optional<std::string> automatic(domain::Frequency frequency) const;
};

} // namespace qvn::adapters
