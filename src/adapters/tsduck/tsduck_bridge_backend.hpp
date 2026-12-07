#pragma once

#include "application/tuner_backend.hpp"

namespace qvn::adapters {

/// @brief Receives through the Windows TSDuck bridge.
class TsduckBridgeBackend final : public application::TunerBackend {
public:
    /// @brief Initializes the bridge backend.
    /// @param request The tuner as TSDuck names it, and the lock wait.
    explicit TsduckBridgeBackend(application::BackendRequest request);

    /// @inheritdoc
    [[nodiscard]] std::size_t tuners() const override { return 1; }
    /// @inheritdoc
    [[nodiscard]] std::unique_ptr<application::Tuner> tuner(std::size_t index) const override;
    /// @inheritdoc
    [[nodiscard]] std::unique_ptr<application::ReceptionFactory> reception(application::GuideStore& events,
        application::SignalBoard& signal) const override;
    /// @inheritdoc
    [[nodiscard]] std::unique_ptr<application::DeviceInventory> inventory() const override;

private:
    application::BackendRequest request_;
};

} // namespace qvn::adapters
