#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "application/channel_streams.hpp"

namespace qvn::application {

/// @brief Describes a tuner held for a recording.
struct RecordingLease {
    /// @brief The opaque process-scoped identifier.
    std::string id;
    /// @brief The channel number claimed.
    std::uint32_t channel;
    /// @brief The tuner index.
    std::size_t tuner;
};

/// @brief Reserves and streams channels for recordings, which outrank viewers and scans.
class RecordingLeases {
public:
    virtual ~RecordingLeases() = default;
    RecordingLeases(const RecordingLeases&) = delete;
    RecordingLeases& operator=(const RecordingLeases&) = delete;

    /// @brief Determines whether the host offers recording leases.
    /// @return True when enabled.
    [[nodiscard]] virtual bool available() const noexcept = 0;

    /// @brief Holds the tuner of a channel's multiplex for a recording.
    /// @param channel The number of the channel.
    /// @return The lease or the channel refusal.
    [[nodiscard]] virtual std::expected<RecordingLease, ChannelOpenError> take(std::uint32_t channel) = 0;

    /// @brief Gives the tuner back.
    /// @param id The opaque lease identifier.
    /// @return Nothing upon release, or why the lease was absent.
    [[nodiscard]] virtual std::expected<void, ChannelOpenError> release(std::string_view id) = 0;

    /// @brief Lists current leases after removing unstarted expired leases.
    /// @return The leases held.
    [[nodiscard]] virtual std::vector<RecordingLease> list() = 0;

    /// @brief Opens a recording stream while preserving the recording claim.
    /// @param number The channel number.
    /// @param id The opaque lease identifier.
    /// @return The stream or the refusal.
    [[nodiscard]] virtual std::expected<std::unique_ptr<ChannelStream>, ChannelOpenError> open(std::uint32_t number, std::string_view id) = 0;

protected:
    RecordingLeases() = default;
};

/// @brief Refuses recording operations on a host that does not provide recording leases.
class DisabledRecordingLeases final : public RecordingLeases {
public:
    /// @inheritdoc
    [[nodiscard]] bool available() const noexcept override { return false; }
    /// @inheritdoc
    [[nodiscard]] std::expected<RecordingLease, ChannelOpenError> take(std::uint32_t) override
    {
        return std::unexpected(ChannelOpenError::recording_disabled);
    }
    /// @inheritdoc
    [[nodiscard]] std::expected<void, ChannelOpenError> release(std::string_view) override
    {
        return std::unexpected(ChannelOpenError::lease_unknown);
    }
    /// @inheritdoc
    [[nodiscard]] std::vector<RecordingLease> list() override { return {}; }
    /// @inheritdoc
    [[nodiscard]] std::expected<std::unique_ptr<ChannelStream>, ChannelOpenError> open(std::uint32_t, std::string_view) override
    {
        return std::unexpected(ChannelOpenError::lease_unknown);
    }
};

} // namespace qvn::application
