#pragma once

#include "application/device_inventory.hpp"

namespace qvn::adapters {

/// @brief Lists the tuners TSDuck finds on the machine.
class TsduckDeviceInventory final : public application::DeviceInventory {
public:
    /// @brief Gets the tuners present now, asking on a thread of its own.
    /// @return The tuners; empty when there are none or they cannot be listed.
    [[nodiscard]] std::vector<application::TunerDevice> list() const override;
};

} // namespace qvn::adapters