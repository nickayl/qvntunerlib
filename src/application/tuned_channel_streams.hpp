#pragma once

#include <cstddef>
#include <memory>
#include <mutex>
#include <vector>

#include "application/channel_streams.hpp"
#include "application/lineup.hpp"
#include "application/multiplex_sharing.hpp"
#include "application/reception.hpp"

namespace qvn::application {

/// @brief Opens channels on shared tuners: viewers of one multiplex share its tuner, which stops when the last leaves.
/// @details It outlives every stream it opened.
class TunedChannelStreams final : public ChannelStreams {
public:
    /// @brief Makes the opener of a line-up.
    /// @param lineup The channels that can be opened.
    /// @param sharing Who holds which tuner.
    /// @param factory What makes the stream of a tuner and the filter of a service.
    /// @param viewer_backlog The bytes of the multiplex a viewer may leave unread before it is cut off.
    TunedChannelStreams(const Lineup& lineup, MultiplexSharing& sharing, ReceptionFactory& factory, std::size_t viewer_backlog);

    ~TunedChannelStreams() override;

    /// @brief Opens a channel for one viewer.
    /// @param number The number the line-up gives the channel.
    /// @return The stream, or why the channel was not opened; a channel not opened holds no tuner.
    [[nodiscard]] std::expected<std::unique_ptr<ChannelStream>, ChannelOpenError> open(std::uint32_t number) override;

private:
    class Reception;
    class Stream;

    const Lineup& lineup_;
    MultiplexSharing& sharing_;
    ReceptionFactory& factory_;
    std::size_t viewer_backlog_;
    std::mutex mutex_;
    std::vector<std::weak_ptr<Reception>> receptions_;
};

} // namespace qvn::application