#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>

#include "application/signal_board.hpp"
#include "application/tuner.hpp"

namespace spdlog { class logger; }

namespace qvn::adapters {

/// @brief Owns one unicast SAT>IP RTSP session and its RTP/RTCP reception.
class SatIpSession final {
public:
    /// @brief The number of tuner indices represented by one configured server.
    static constexpr std::size_t tuner_count = 1;
    /// @brief Initializes an unopened session.
    /// @param source The configured RTSP server address.
    /// @param index The local tuner index; one configured session uses index zero.
    /// @param wait The longest wait for setup, play and lock.
    SatIpSession(std::string source, std::size_t index, std::chrono::milliseconds wait);
    /// @brief Initializes an unopened session with an explicit diagnostic sink.
    /// @param source The configured RTSP server address.
    /// @param index The local tuner index.
    /// @param wait The longest wait for setup, play and lock.
    /// @param logger The diagnostic sink.
    SatIpSession(std::string source, std::size_t index, std::chrono::milliseconds wait, std::shared_ptr<spdlog::logger> logger);
    ~SatIpSession();

    SatIpSession(const SatIpSession&) = delete;
    SatIpSession& operator=(const SatIpSession&) = delete;

    /// @brief Tunes and starts playing a multiplex, waiting for an announced lock.
    /// @param multiplex The carrier.
    /// @return The named refusal, or success.
    [[nodiscard]] std::expected<void, application::TunerError> start(const domain::Multiplex& multiplex);
    /// @brief Tears down the session and releases its sockets.
    void stop() noexcept;
    /// @brief Takes the next available transport packets.
    /// @return Bytes valid until the next packet read.
    [[nodiscard]] std::span<const std::uint8_t> packets();
    /// @brief Reads the most recent real-time reception announcement.
    /// @return Its reading or the refusal when the session or announcement is lost.
    [[nodiscard]] std::expected<application::SignalReading, application::TunerError> signal();
    /// @brief Probes the configured server without creating a tuner session.
    /// @return True when the server answers RTSP.
    [[nodiscard]] bool present() const;

private:
    class Connection;
    std::unique_ptr<Connection> connection_;
    std::string source_;
    std::size_t index_;
    std::chrono::milliseconds wait_;
    std::shared_ptr<spdlog::logger> logger_;
};

} // namespace qvn::adapters
