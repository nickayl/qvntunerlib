#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>
#include "application/tuner.hpp"

namespace qvn::application {

/// @brief Describes one tuner a machine has.
struct TunerDevice {
    /// @brief The name the machine gives the tuner.
    std::string name;
    /// @brief What else the driver says of it; may be empty.
    std::string detail;
    /// @brief The delivery systems it receives, as the standards name them.
    std::vector<std::string> systems;
    /// @brief The USB vendor, when the driver exposes a valid identifier.
    std::optional<std::uint16_t> vendor_id{};
    /// @brief The USB product, when the driver exposes a valid identifier.
    std::optional<std::uint16_t> product_id{};
};

/// @brief Lists the tuners of a machine.
class DeviceInventory {
public:
    virtual ~DeviceInventory() = default;

    /// @brief Gets the tuners present now.
    /// @return The ordered tuners, or the reason they could not be listed.
    [[nodiscard]] virtual std::expected<std::vector<TunerDevice>, TunerError> list() const = 0;
};

} // namespace qvn::application
