#pragma once

#include <chrono>
#include <expected>
#include <memory>
#include <string>

#include "application/tuner.hpp"
#include "application/signal_board.hpp"

namespace ts {
class DuckContext;
class Tuner;
class TSScanner;
} // namespace ts

namespace qvn::adapters {

class TsduckPlatform;

/// @brief Holds one TSDuck tuner with what it needs around it: the COM thread, the context, the last failure.
/// @details A session is made, used and destroyed on one thread.
class TsduckSession final {
public:
    /// @brief Makes the session of one device; the device is opened by the first tune.
    /// @param device The device as TSDuck names it, such as ":0" for the first adapter.
    /// @param lock_wait The longest wait for a lock.
    TsduckSession(std::string device, std::chrono::milliseconds lock_wait, const TsduckPlatform& platform);

    /// @brief Whether the platform requires independent NIT confirmation of a pipe.
    [[nodiscard]] bool requires_pipe_confirmation() const noexcept;

    /// @brief Closes the device.
    ~TsduckSession();
    TsduckSession(const TsduckSession&) = delete;
    TsduckSession& operator=(const TsduckSession&) = delete;

    /// @brief Opens the device when needed, locks it to a multiplex and starts it.
    /// @param multiplex The multiplex to lock to.
    /// @return Nothing once packets can be received, or why not; a failed tune leaves the device closed.
    [[nodiscard]] std::expected<void, application::TunerError> tune(const domain::Multiplex& multiplex);

    /// @brief Gets the started tuner.
    /// @return The tuner of TSDuck.
    [[nodiscard]] ts::Tuner& tuner() noexcept;

    /// @brief Gets the context the tables of this tuner are read in.
    /// @return The context of TSDuck.
    [[nodiscard]] ts::DuckContext& duck() noexcept;

    /// @brief Gets the longest wait for a lock.
    /// @return The wait.
    [[nodiscard]] std::chrono::milliseconds lock_wait() const noexcept;

    /// @brief Confirms a selected DVB-T2 pipe before reception and restarts on success.
    [[nodiscard]] std::expected<void, application::TunerError> verify_reception(const domain::Multiplex& multiplex);

    /// @brief Reads tables through TSDuck, which owns the scanner start/stop cycle.
    [[nodiscard]] std::expected<std::unique_ptr<ts::TSScanner>, application::TunerError> scan_tables();

    /// @brief Starts reception again after a table scan.
    [[nodiscard]] std::expected<void, application::TunerError> restart_reception();

    /// @brief Reads calibrated platform signal information, if available.
    [[nodiscard]] std::optional<application::SignalReading> read_signal();

    /// @brief Forgets the last failure.
    void clear_failure();

    /// @brief Gets what TSDuck said about the last failure.
    /// @return The message, empty when nothing failed since it was cleared.
    [[nodiscard]] const std::string& last_failure() const noexcept;

    /// @brief Names the last failure.
    /// @return The failure the message stands for, `failed` when this build does not list it.
    [[nodiscard]] application::TunerError failure_reason() const;

private:
    class State;

    std::unique_ptr<State> state_;
};

} // namespace qvn::adapters
