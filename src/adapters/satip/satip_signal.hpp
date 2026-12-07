#pragma once

#include <cstdint>
#include <optional>
#include <span>

#include "application/signal_board.hpp"

namespace qvn::adapters {

/// @brief Reads the SES1 RTCP announcement without interpreting absent or invalid measures.
class SatIpSignal final {
public:
    /// @brief Decodes the announcement's APP name and payload.
    /// @param name The big-endian four-byte APP name.
    /// @param payload The identifier, length and text following the name.
    /// @return The reading, or none for a malformed or unrelated announcement.
    [[nodiscard]] std::optional<application::SignalReading> read(std::uint32_t name, std::span<const std::uint8_t> payload) const;
};

} // namespace qvn::adapters
