#pragma once

#include "adapters/hdhomerun/hdhomerun_session.hpp"
#include "adapters/packetinput/packet_input.hpp"

namespace qvn::adapters {

/// @brief Scans a network HDHomeRun through its libhdhomerun session.
using HdHomeRunNetworkTuner = PacketInputTuner<HdHomeRunSession>;

/// @brief Receives multiplexes from one configured HDHomeRun device.
class HdHomeRunBackend final : public application::TunerBackend {
public:
    /// @brief Makes a backend for the configured network device.
    /// @param request The device source, lock wait and decoder.
    explicit HdHomeRunBackend(application::BackendRequest request);

    /// @inheritdoc
    [[nodiscard]] std::size_t tuners() const override;
    /// @inheritdoc
    [[nodiscard]] std::unique_ptr<application::Tuner> tuner(std::size_t index) const override;
    /// @inheritdoc
    [[nodiscard]] std::unique_ptr<application::ReceptionFactory> reception(application::GuideStore& events, application::SignalBoard& signal) const override;
    /// @inheritdoc
    [[nodiscard]] std::unique_ptr<application::DeviceInventory> inventory() const override;

private:
    application::BackendRequest request_;
    std::size_t count_;
};

} // namespace qvn::adapters
