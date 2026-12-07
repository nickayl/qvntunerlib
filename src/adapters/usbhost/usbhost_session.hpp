#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>

#include "application/device_inventory.hpp"
#include "application/signal_board.hpp"
#include "application/tuner.hpp"

namespace qvn::adapters {

/// @brief Owns the two connections of the qvnusbdvb version-two bridge.
class UsbHostSession final {
public:
    /// @brief Initializes an unopened bridge session.
    /// @param source The local socket path.
    /// @param index The tuner index; the bridge serves only index zero.
    /// @param wait The longest wait for lock.
    UsbHostSession(std::string source, std::size_t index, std::chrono::milliseconds wait);
    ~UsbHostSession();

    /// @brief Opens control, tunes the bridge and opens the stream.
    /// @param multiplex The carrier.
    /// @return The refusal, or success.
    [[nodiscard]] std::expected<void, application::TunerError> start(const domain::Multiplex& multiplex);
    /// @brief Closes both connections, releasing the tuner.
    void stop() noexcept;
    /// @brief Reads aligned transport packets without waiting.
    /// @return The bytes, valid until the next call to packets.
    [[nodiscard]] std::span<const std::uint8_t> packets();
    /// @brief Reads tuner status from the bridge.
    /// @return Lock state or device failure; no invented measures.
    [[nodiscard]] std::expected<application::SignalReading, application::TunerError> signal();

    /// @brief Lists the device when the bridge is present.
    /// @return A device, or none when the bridge cannot be reached.
    [[nodiscard]] std::optional<application::TunerDevice> device();

private:
    struct Connection;
    std::unique_ptr<Connection> connection_;
    std::string source_;
    std::size_t index_;
    std::chrono::milliseconds wait_;
};

} // namespace qvn::adapters
