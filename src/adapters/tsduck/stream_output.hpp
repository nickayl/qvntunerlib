#pragma once

#include <functional>
#include <utility>
#include "application/guide_store.hpp"
#include "application/packet_fan_out.hpp"
#include "application/signal_board.hpp"
#include "application/stream_diagnostic.hpp"

namespace qvn::adapters {

/// @brief Consumers of one reception, called on its reading thread.
struct StreamOutput {
    /// @brief Receives whole transport packets.
    std::function<void(std::span<const std::uint8_t>)> packets;
    /// @brief Receives an announced event.
    std::function<void(application::GuideEvent)> event;
    /// @brief Receives a signal reading.
    std::function<void(const application::SignalReading&)> signal;
    /// @brief Receives notification that the stream ended.
    std::function<void()> end;
    /// @brief Receives the stream outcome; null when no sink was supplied.
    std::shared_ptr<application::StreamDiagnostic> diagnostic{};
};

/// @brief Connects reception callbacks to the application stores.
[[nodiscard]] inline StreamOutput stream_output(application::PacketFanOut& packets, application::GuideStore& events,
    application::SignalBoard& signal, std::size_t tuner, std::shared_ptr<application::StreamDiagnostic> diagnostic = {})
{
    return {
        [&packets](std::span<const std::uint8_t> read) { packets.publish(read); },
        [&events](application::GuideEvent event) {
            static_cast<void>(events.put(std::move(event), std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())));
        },
        [&signal, tuner](const application::SignalReading& reading) { signal.publish(tuner, reading); },
        [&signal, tuner, &packets] { signal.clear(tuner); packets.close(); },
        std::move(diagnostic)
    };
}

} // namespace qvn::adapters
