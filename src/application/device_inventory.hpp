#pragma once

#include <string>
#include <vector>

namespace qvn::application {

/// @brief Describes one tuner a machine has.
struct TunerDevice {
    /// @brief The name the machine gives the tuner.
    std::string name;
    /// @brief What else the driver says of it; may be empty.
    std::string detail;
    /// @brief The delivery systems it receives, as the standards name them.
    std::vector<std::string> systems;
};

/// @brief Lists the tuners of a machine.
class DeviceInventory {
public:
    virtual ~DeviceInventory() = default;

    /// @brief Gets the tuners present now.
    /// @return The tuners in the order the machine numbers them; empty when there are none or they cannot be listed.
    [[nodiscard]] virtual std::vector<TunerDevice> list() const = 0;
};

} // namespace qvn::application