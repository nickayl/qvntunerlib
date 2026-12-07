#pragma once

#include "delivery/delivery_frontend.hpp"
#include "delivery/satip_announcement.hpp"

namespace qvn::delivery {

/// @brief Serves the UPnP description of a SAT>IP server, separate from its RTSP transport.
class SatIpDescriptionFrontend final : public HttpDeliveryFrontend {
public:
    /// @brief Makes the description endpoint.
    /// @param device The description of the server.
    /// @param logger The host logger.
    SatIpDescriptionFrontend(const SatIpDeviceDescription& device, std::shared_ptr<spdlog::logger> logger)
        : HttpDeliveryFrontend(std::move(logger)), document_(device.xml()) {}
    ~SatIpDescriptionFrontend() override { stop(); }

protected:
    /// @inheritdoc
    [[nodiscard]] std::string_view name() const override { return "SAT>IP description"; }
    /// @inheritdoc
    void mount(httplib::Server& server) override;
    /// @inheritdoc
    [[nodiscard]] std::string_view log_route(const httplib::Request& request) const override;

private:
    std::string document_;
};

} // namespace qvn::delivery
