#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace qvn::application {

/// @brief Produces opaque recording capabilities from a cryptographic entropy source.
class RecordingLeaseIds {
public:
    virtual ~RecordingLeaseIds() = default;

    /// @brief Reads 128 random bits.
    /// @return The bits, or none when secure entropy is unavailable.
    [[nodiscard]] virtual std::optional<std::array<std::uint8_t, 16>> next() = 0;

protected:
    RecordingLeaseIds() = default;
};

} // namespace qvn::application
