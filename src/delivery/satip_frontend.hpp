#pragma once

#include <chrono>

#include "application/multiplex_streams.hpp"
#include "application/signal_board.hpp"
#include "delivery/delivery_frontend.hpp"

namespace qvn::delivery {

/// @brief Options for the native RTSP lifecycle.
struct SatIpFrontendOptions {
    /// @brief Time without RTSP session activity before its viewer lease is reclaimed.
    static constexpr std::chrono::seconds default_reclamation{30};
    /// @brief Reclaim duration; the C ABI producer uses the documented default.
    std::chrono::seconds reclamation = default_reclamation;
};

/// @brief Serves the terrestrial and cable SAT>IP unicast subset through LIVE555.
class SatIpFrontend final : public DeliveryFrontend {
public:
    /// @brief Makes an opt-in RTSP frontend over the shared tuner and its signal readings.
    /// @param streams The shared multiplex viewer role.
    /// @param signal The role providing tuner signal readings.
    /// @param logger The host logger.
    /// @param options The RTSP lifecycle options.
    SatIpFrontend(application::MultiplexStreams& streams, const application::SignalReadings& signal, std::shared_ptr<spdlog::logger> logger, SatIpFrontendOptions options = {});
    /// @brief Stops the serving runtime.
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
    SatIpFrontendOptions options_;
    std::unique_ptr<Runtime> runtime_;
};

} // namespace qvn::delivery
