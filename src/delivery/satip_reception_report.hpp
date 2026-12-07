#pragma once

#include "application/signal_board.hpp"
#include "delivery/satip_tuning.hpp"

#include <cstdint>
#include <vector>

namespace qvn::delivery {

/// @brief Encodes the SES1 RTCP APP reception report without guessing a lock.
class SatIpReceptionReport final {
public:
    /// @brief Writes the complete padded RTCP APP packet.
    /// @param tuner The zero-based tuner index.
    /// @param reading The current reading, or none when unreported.
    /// @param ssrc The RTP sender identifier.
    /// @param parameters The validated delivery-specific report fields.
    /// @return The network-order packet.
    [[nodiscard]] std::vector<std::uint8_t> packet(std::size_t tuner,
        const std::optional<application::SignalReading>& reading, std::uint32_t ssrc, const SatIpReceptionParameters& parameters) const;
};

} // namespace qvn::delivery
