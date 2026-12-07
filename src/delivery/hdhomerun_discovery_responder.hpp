#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <thread>

#include <spdlog/logger.h>

#include "delivery/delivery_frontend.hpp"
#include "delivery/hdhomerun_discovery.hpp"

namespace qvn::delivery {

class UdpSocket;

/// @brief Answers the discovery requests HDHomeRun clients broadcast, over IPv4 UDP, on a thread of its own.
class HdHomeRunDiscoveryResponder final {
public:
    /// @brief Makes the responder of one device.
    /// @param codec What reads a request and writes the reply.
    /// @param http_port The port the device serves its documents on, named in every reply.
    /// @param logger Where the start, the stop and each answer are logged.
    HdHomeRunDiscoveryResponder(HdHomeRunDiscovery codec, std::uint16_t http_port, std::shared_ptr<spdlog::logger> logger);

    /// @brief Stops answering.
    ~HdHomeRunDiscoveryResponder();
    HdHomeRunDiscoveryResponder(const HdHomeRunDiscoveryResponder&) = delete;
    HdHomeRunDiscoveryResponder& operator=(const HdHomeRunDiscoveryResponder&) = delete;

    /// @brief Binds the socket and starts answering.
    /// @param host The IPv4 address to listen on, "0.0.0.0" for every interface.
    /// @param port The port to listen on, 0 for one the system picks.
    /// @return The port bound, or why nothing was started. A reply names the local address that routes to
    /// the client that asked.
    [[nodiscard]] std::expected<std::uint16_t, FrontendError> start(const std::string& host, std::uint16_t port);

    /// @brief Stops answering and closes the socket. Does nothing when not started.
    void stop();

private:
    void answer_until(const std::stop_token& stop) const;

    HdHomeRunDiscovery codec_;
    std::uint16_t http_port_;
    std::shared_ptr<spdlog::logger> logger_;
    std::unique_ptr<UdpSocket> socket_;
    std::jthread answering_;
};

} // namespace qvn::delivery