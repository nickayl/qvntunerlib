#pragma once

#include "adapters/tsduck/tsduck_platform.hpp"
#include "application/device_inventory.hpp"

namespace qvn::adapters {

/// @brief Lists tuners with the injected platform's USB identification.
class TsduckDeviceInventory final : public application::DeviceInventory {
public:
    /// @brief Initializes the inventory; the platform outlives it.
    explicit TsduckDeviceInventory(const TsduckPlatform& platform) : platform_(platform) {}

    /// @brief Gets tuners now, asking on a thread of its own.
    [[nodiscard]] std::vector<application::TunerDevice> list() const override;

private:
    const TsduckPlatform& platform_;
};

} // namespace qvn::adapters
