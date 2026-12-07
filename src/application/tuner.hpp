#pragma once

#include <expected>
#include <string_view>
#include <vector>

#include "application/channel_numbering.hpp"
#include "application/multiplex_sharing.hpp"

namespace qvn::application {

/// @brief Names why a tuner did not do what it was asked.
enum class TunerError {
    /// @brief Another holder has the tuner, or it was released a moment ago.
    busy,
    /// @brief The carrier gave no lock within the wait.
    no_signal,
    /// @brief The device left the machine.
    gone,
    /// @brief The tuner failed in a way this build does not name.
    failed,
};

/// @brief Gets the stable code of a tuner failure.
/// @param error The failure.
/// @return A lowercase, dot-separated code.
[[nodiscard]] constexpr std::string_view code_of(TunerError error) noexcept
{
    switch (error) {
    case TunerError::busy:
        return "tuner.busy";
    case TunerError::no_signal:
        return "tuner.no_signal";
    case TunerError::gone:
        return "tuner.gone";
    case TunerError::failed:
        return "tuner.failed";
    }
    return "tuner.unknown";
}

/// @brief Defines what a scan asks of one tuner.
class Tuner {
public:
    virtual ~Tuner() = default;

    /// @brief Locks the tuner to a multiplex.
    /// @param multiplex The multiplex to lock to.
    /// @return Nothing once locked, or why the tuner did not lock.
    [[nodiscard]] virtual std::expected<void, TunerError> tune(const domain::Multiplex& multiplex) = 0;

    /// @brief Reads the services of the multiplex the tuner is locked to.
    /// @return The services its tables name, or why they could not be read.
    [[nodiscard]] virtual std::expected<std::vector<ScannedService>, TunerError> read_services() = 0;

protected:
    Tuner() = default;
    Tuner(const Tuner&) = default;
    Tuner& operator=(const Tuner&) = default;
};

} // namespace qvn::application