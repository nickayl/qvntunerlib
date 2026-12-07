#pragma once

#include "delivery/udp_socket.hpp"
#include "application/carrier_plan.hpp"

#include <memory>
#include <string>
#include <thread>

namespace qvn::delivery {

/// @brief The stable description and SSDP announcement of a SAT>IP device.
class SatIpDeviceDescription final {
public:
    /// @brief Makes the description of the supported delivery systems in the configured carrier plan.
    /// @param device_id The configured unique device identifier.
    /// @param rtsp_port The bound RTSP port.
    /// @param plan The configured carrier plan.
    /// @param tuners The count of physical tuners.
    /// @return The device, or none when no supported delivery systems are configured.
    [[nodiscard]] static std::optional<SatIpDeviceDescription> make(std::uint32_t device_id, std::uint16_t rtsp_port,
        const application::CarrierPlan& plan, std::size_t tuners);
    /// @brief Returns the UPnP device description.
    [[nodiscard]] std::string xml() const;
    /// @brief Returns the SSDP notification for this device.
    [[nodiscard]] std::string notification(std::string_view location, bool alive) const;
private:
    SatIpDeviceDescription(std::uint32_t device_id, std::uint16_t rtsp_port, std::string capabilities);
    std::string uuid_;
    std::uint16_t port_;
    std::string capabilities_;
};

/// @brief Announces the opted-in SAT>IP device on the local network.
class SatIpAnnouncement final {
public:
    /// @brief Starts multicast announcements when the wildcard or LAN interface has a route.
    SatIpAnnouncement(SatIpDeviceDescription device, const std::string& host, std::uint16_t http_port);
    ~SatIpAnnouncement();
    SatIpAnnouncement(const SatIpAnnouncement&) = delete;
    SatIpAnnouncement& operator=(const SatIpAnnouncement&) = delete;
    /// @brief Reports whether the initial datagram was sent.
    [[nodiscard]] bool started() const noexcept { return started_; }
private:
    SatIpDeviceDescription device_;
    UdpSocket socket_;
    std::string location_;
    sockaddr_in peer_{};
    bool started_ = false;
    std::jthread worker_;
};

} // namespace qvn::delivery
