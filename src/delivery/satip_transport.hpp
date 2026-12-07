#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace qvn::delivery {

/// @brief The validated RTP and RTCP unicast client ports.
struct SatIpTransport {
    /// @brief The even RTP receiver port.
    std::uint16_t rtp;
    /// @brief The following RTCP receiver port.
    std::uint16_t rtcp;

    /// @brief Reads the unicast Transport header before reserving a tuner.
    /// @param request The bounded RTSP request.
    /// @return The adjacent even/odd port pair, or none for an unsupported transport.
    [[nodiscard]] static std::optional<SatIpTransport> read(std::string_view request);
};

} // namespace qvn::delivery
