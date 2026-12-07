#pragma once

#include <chrono>
#include <expected>
#include <memory>
#include <string>
#include <thread>

#include "adapters/tsduck/stream_output.hpp"
#include "application/reception.hpp"
#include "application/signal_board.hpp"

namespace qvn::adapters {

class TsduckPlatform;

/// @brief Reads a whole multiplex from a tuner on a thread of its own and publishes its packets.
class TsduckMultiplexStream final : public application::MultiplexStream {
public:
    /// @brief Makes the stream of one device; nothing is opened until it starts.
    /// @param device The device as TSDuck names it, such as ":0" for the first adapter.
    /// @param lock_wait The longest wait for a lock.
    /// @param packets Where the packets of the multiplex are published; closed when the stream ends.
    /// @param events The store the events the multiplex announces are kept in; it outlives this object.
    /// @param signal The board the signal is read onto about once a second; it outlives this object.
    /// @param tuner The index the board knows this tuner by.
    /// @param platform The shared platform; null is refused.
    /// @param diagnostic The optional stream outcome sink.
    TsduckMultiplexStream(std::string device, std::chrono::milliseconds lock_wait, application::PacketFanOut& packets,
        application::GuideStore& events, application::SignalBoard& signal, std::size_t tuner, std::shared_ptr<const TsduckPlatform> platform,
        std::shared_ptr<application::StreamDiagnostic> diagnostic = {});

    /// @brief Makes a stream with callbacks that receive its output.
    /// @param device The tuner device name.
    /// @param lock_wait The longest wait for a lock.
    /// @param output The output callbacks.
    /// @param platform The shared platform; null is refused.
    TsduckMultiplexStream(std::string device, std::chrono::milliseconds lock_wait, StreamOutput output, std::shared_ptr<const TsduckPlatform> platform);

    /// @brief Stops reading and waits for the reading thread.
    ~TsduckMultiplexStream() override;

    /// @brief Locks the tuner to a multiplex and starts publishing its packets.
    /// @param multiplex The multiplex to read; it must outlive the call alone.
    /// @return Nothing once the tuner is locked, or why it did not lock. A lock lost later ends the stream,
    /// which its readers see as the source ending.
    [[nodiscard]] std::expected<void, application::TunerError> start(const domain::Multiplex& multiplex) override;

    /// @brief Stops reading; the readers see the source ending. Does nothing when not started.
    void stop() override;

private:
    std::string device_;
    std::chrono::milliseconds lock_wait_;
    StreamOutput output_;
    std::shared_ptr<const TsduckPlatform> platform_;
    std::jthread reading_;
};

} // namespace qvn::adapters
