#pragma once

#include <stdexcept>
#include <utility>
#include "adapters/tsduck/tsduck_platform.hpp"
#include "application/device_inventory.hpp"

namespace qvn::adapters {

/// @brief Lists tuners with the injected platform's USB identification.
class TsduckDeviceInventory final : public application::DeviceInventory {
public:
    /// @brief Initializes the inventory with a shared platform.
    /// @param platform The platform; null is refused.
    explicit TsduckDeviceInventory(std::shared_ptr<const TsduckPlatform> platform) : platform_(std::move(platform))
    {
        if (!platform_) { throw std::invalid_argument("platform"); }
    }

    /// @brief Gets tuners now, asking on a thread of its own.
    [[nodiscard]] std::vector<application::TunerDevice> list() const override;

private:
    std::shared_ptr<const TsduckPlatform> platform_;
};

} // namespace qvn::adapters
