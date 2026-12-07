#pragma once

#include <memory>
#include <optional>
#include <string>

#include "application/channel_streams.hpp"
#include "application/recording_leases.hpp"
#include "application/lineup_source.hpp"
#include "delivery/delivery_frontend.hpp"
#include "delivery/hdhomerun_documents.hpp"

namespace qvn::delivery {

/// @brief Answers an HDHomeRun client: the device, its line-up and its scan status.
class HdHomeRunFrontend final : public HttpDeliveryFrontend {
public:
    /// @brief Makes the frontend of one emulated device.
    /// @param device The device; its base address is taken from each request, never from this value.
    /// @param lineup The line-up served, read at each request.
    /// @param streams The viewer stream role; it outlives the frontend.
    /// @param recordings The recording stream role; it outlives the frontend.
    /// @param logger The logger of the host.
    HdHomeRunFrontend(DeviceIdentity device, const application::LineupSource& lineup, application::ChannelStreams& streams, application::RecordingLeases& recordings,
        std::shared_ptr<spdlog::logger> logger);

    ~HdHomeRunFrontend() override;

protected:
    /// @inheritdoc
    [[nodiscard]] std::string_view name() const override { return "HDHomeRun"; }

    /// @inheritdoc
    void mount(httplib::Server& server) override;

    /// @inheritdoc
    [[nodiscard]] std::string_view log_route(const httplib::Request& request) const override;

private:
    /// @brief Gets the device address used by the client.
    /// @param request The request carrying the Host authority.
    /// @return The device, or none for an invalid authority.
    [[nodiscard]] std::optional<DeviceIdentity> device_reached_by(const httplib::Request& request) const;

    DeviceIdentity device_;
    const application::LineupSource& lineup_;
    application::ChannelStreams& streams_;
    application::RecordingLeases& recordings_;
    HdHomeRunDocuments documents_;
};

} // namespace qvn::delivery
