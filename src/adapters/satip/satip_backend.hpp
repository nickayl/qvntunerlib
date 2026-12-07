#pragma once

#include "adapters/packetinput/packet_input.hpp"
#include "adapters/satip/satip_session.hpp"

namespace qvn::adapters {

/// @brief Scans through the configured SAT>IP server's RTSP session.
using SatIpTuner = PacketInputTuner<SatIpSession>;

/// @brief Receives multiplexes from one configured SAT>IP server.
class SatIpBackend final : public application::TunerBackend {
public:
    /// @brief Initializes the backend without opening a tuner session.
    /// @param request The server address, lock wait and decoder.
    explicit SatIpBackend(application::BackendRequest request);
    /// @inheritdoc
    [[nodiscard]] std::size_t tuners() const override { return SatIpSession::tuner_count; }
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
