#pragma once

#include <cstddef>
#include <expected>
#include <memory>

#include "application/channel_streams.hpp"
#include "domain/multiplex.hpp"

namespace qvn::application {

/// @brief A viewer of a whole carrier and the index of its shared tuner.
struct MultiplexView {
    /// @brief The raw packet stream, owning the viewer claim.
    std::unique_ptr<ChannelStream> stream;
    /// @brief The zero-based tuner index.
    std::size_t tuner;
};

/// @brief Opens a raw multiplex as a viewer, sharing the same reception and recording precedence as channels.
class MultiplexStreams {
public:
    virtual ~MultiplexStreams() = default;
    /// @brief Opens the carrier until the returned view is destroyed or preempted.
    /// @param multiplex The carrier to receive.
    /// @return The shared raw view, or a named refusal.
    [[nodiscard]] virtual std::expected<MultiplexView, ChannelOpenError> open_multiplex(const domain::Multiplex& multiplex) = 0;
protected:
    MultiplexStreams() = default;
};

} // namespace qvn::application
