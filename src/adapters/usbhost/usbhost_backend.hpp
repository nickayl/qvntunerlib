#pragma once

#include "adapters/packetinput/packet_input.hpp"
#include "adapters/usbhost/usbhost_session.hpp"

namespace qvn::adapters {

/// @brief Reads a USB tuner through its local bridge.
using UsbHostTuner = PacketInputTuner<UsbHostSession>;

/// @brief Receives multiplexes from the one tuner of the configured bridge.
class UsbHostBackend final : public application::TunerBackend {
public:
    /// @brief Initializes the backend.
    /// @param request The bridge path and decoder.
    explicit UsbHostBackend(application::BackendRequest request);
    /// @inheritdoc
    [[nodiscard]] std::size_t tuners() const override { return 1; }
    /// @inheritdoc
    [[nodiscard]] std::unique_ptr<application::Tuner> tuner(std::size_t index) const override;
    /// @inheritdoc
    [[nodiscard]] std::unique_ptr<application::ReceptionFactory> reception(application::GuideStore& events, application::SignalBoard& signal) const override;
    /// @inheritdoc
    [[nodiscard]] std::unique_ptr<application::DeviceInventory> inventory() const override;
private:
    application::BackendRequest request_;
};

} // namespace qvn::adapters
