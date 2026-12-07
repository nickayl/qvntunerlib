#pragma once

#include "application/multiplex_streams.hpp"
#include "application/signal_board.hpp"
#include "delivery/delivery_frontend.hpp"

namespace qvn::delivery {

/// @brief Serves the terrestrial and cable SAT>IP unicast subset through LIVE555.
class SatIpFrontend final : public DeliveryFrontend {
public:
    /// @brief Makes an opt-in RTSP frontend over the shared tuner and its signal readings.
    /// @param streams The shared multiplex viewer role.
    /// @param signal The role providing tuner signal readings.
    /// @param logger The host logger.
    SatIpFrontend(application::MultiplexStreams& streams, const application::SignalReadings& signal, std::shared_ptr<spdlog::logger> logger);
    ~SatIpFrontend() override;

protected:
    /// @inheritdoc
    [[nodiscard]] std::string_view name() const override { return "SAT>IP"; }

private:
    class Runtime;
    /// @inheritdoc
    [[nodiscard]] std::expected<std::uint16_t, FrontendError> bind(const std::string& host, std::uint16_t port) override;
    /// @inheritdoc
    void shutdown() override;
    application::MultiplexStreams& streams_;
    const application::SignalReadings& signal_;
    std::unique_ptr<Runtime> runtime_;
};

} // namespace qvn::delivery
