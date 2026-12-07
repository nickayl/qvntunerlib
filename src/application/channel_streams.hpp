#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <string_view>
#include <vector>

#include "application/packet_fan_out.hpp"

namespace qvn::application {

/// @brief Names why a channel was not opened.
enum class ChannelOpenError {
    /// @brief The line-up holds no channel of that number.
    unknown_channel,
    /// @brief Every tuner is held on another multiplex.
    tuner_busy,
    /// @brief The tuner did not lock to the multiplex of the channel.
    no_signal,
    /// @brief The tuner failed for a reason this build does not name.
    failed,
    /// @brief The lease is absent, released or expired.
    lease_unknown,
    /// @brief The lease holds a different channel.
    lease_channel_mismatch,
    /// @brief The host does not offer recording leases.
    recording_disabled,
    /// @brief This carrier requires a physical layer pipe.
    plp_required,
    /// @brief The device cannot select the requested pipe.
    plp_unsupported,
};

/// @brief Gets the stable code of a channel refusal.
/// @param error The refusal.
/// @return A lowercase, dot-separated code.
[[nodiscard]] constexpr std::string_view code_of(ChannelOpenError error) noexcept
{
    switch (error) {
    case ChannelOpenError::unknown_channel:
        return "channel.unknown";
    case ChannelOpenError::tuner_busy:
        return "tuner.busy";
    case ChannelOpenError::no_signal:
        return "tuner.no_signal";
    case ChannelOpenError::lease_unknown:
        return "lease.unknown";
    case ChannelOpenError::lease_channel_mismatch:
        return "lease.channel_mismatch";
    case ChannelOpenError::recording_disabled:
        return "recording.disabled";
    case ChannelOpenError::plp_required:
        return "tuner.plp_required";
    case ChannelOpenError::plp_unsupported:
        return "tuner.plp_unsupported";
    case ChannelOpenError::failed:
        return "tuner.failed";
    }
    return "channel.failed";
}

/// @brief Represents one viewer's stream of one channel; destroying it gives the tuner back.
class ChannelStream {
public:
    virtual ~ChannelStream() = default;
    ChannelStream(const ChannelStream&) = delete;
    ChannelStream& operator=(const ChannelStream&) = delete;

    /// @brief Takes the next bytes of the channel, a transport stream of one program.
    /// @param wait The longest wait.
    /// @return The bytes, or why none came.
    [[nodiscard]] virtual std::expected<std::vector<std::uint8_t>, StreamEnd> read(std::chrono::milliseconds wait) = 0;

protected:
    ChannelStream() = default;
};

/// @brief Opens the stream of a channel of the line-up.
class ChannelStreams {
public:
    virtual ~ChannelStreams() = default;

    /// @brief Opens a channel for one viewer.
    /// @param number The number the line-up gives the channel.
    /// @return The stream, or why the channel was not opened.
    [[nodiscard]] virtual std::expected<std::unique_ptr<ChannelStream>, ChannelOpenError> open(std::uint32_t number) = 0;

protected:
    ChannelStreams() = default;
    ChannelStreams(const ChannelStreams&) = default;
    ChannelStreams& operator=(const ChannelStreams&) = default;
};

} // namespace qvn::application
