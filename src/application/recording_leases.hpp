#pragma once

#include <cstdint>
#include <expected>

#include "application/multiplex_sharing.hpp"

namespace qvn::application {

/// @brief Identifies a tuner held for a recording.
struct RecordingLeaseId {
    /// @brief The identifier, unique while the process lives.
    std::uint64_t value;

    /// @brief Compares two identifiers.
    [[nodiscard]] friend constexpr bool operator==(RecordingLeaseId, RecordingLeaseId) noexcept = default;
};

/// @brief Holds tuners for recordings, which outrank viewers and scans.
class RecordingLeases {
public:
    virtual ~RecordingLeases() = default;
    RecordingLeases(const RecordingLeases&) = delete;
    RecordingLeases& operator=(const RecordingLeases&) = delete;

    /// @brief Holds the tuner of a channel's multiplex for a recording.
    /// @param channel The number of the channel.
    /// @return The lease, or <see cref="LeaseError::tuner_busy"/> when every tuner records or the channel is unknown.
    [[nodiscard]] virtual std::expected<RecordingLeaseId, LeaseError> take(std::uint32_t channel) = 0;

    /// @brief Gives a tuner back.
    /// @param lease The lease; one already given back is ignored.
    virtual void release(RecordingLeaseId lease) = 0;

protected:
    RecordingLeases() = default;
};

} // namespace qvn::application