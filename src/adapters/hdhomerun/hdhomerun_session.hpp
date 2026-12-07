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

namespace qvn::adapters {

/// @brief Owns a libhdhomerun device, its lock and its streaming target.
class HdHomeRunSession final {
public:
    /// @brief Opens no network connection until tuned.
    /// @param source The device address or device identifier.
    /// @param index The tuner index.
    /// @param wait The longest time to poll for lock.
    HdHomeRunSession(std::string source, std::size_t index, std::chrono::milliseconds wait);
    ~HdHomeRunSession();
    HdHomeRunSession(const HdHomeRunSession&) = delete;
    HdHomeRunSession& operator=(const HdHomeRunSession&) = delete;

    /// @brief Acquires the tuner, tunes it and starts receiving packets.
    /// @param multiplex The carrier.
    /// @return The refusal, or success.
    [[nodiscard]] std::expected<void, application::TunerError> start(const domain::Multiplex& multiplex);
    /// @brief Stops the target and releases only this session's lock.
    void stop() noexcept;
    /// @brief Reads whole packets currently available.
    /// @return Bytes valid until the next call to this session.
    [[nodiscard]] std::span<const std::uint8_t> packets();
    /// @brief Reads the device's lock and percentage measures.
    /// @return The reading, or the communication failure.
    [[nodiscard]] std::expected<application::SignalReading, application::TunerError> signal();
    /// @brief Counts tuners of the configured device presently found.
    /// @param source The address or identifier.
    /// @return Zero when not found.
    [[nodiscard]] static std::size_t count(const std::string& source);

private:
    struct Device;
    std::unique_ptr<Device> device_;
    std::string source_;
    std::size_t index_;
    std::chrono::milliseconds wait_;
};

} // namespace qvn::adapters
