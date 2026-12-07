#pragma once

#include <expected>
#include <memory>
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
    /// @brief Multiple DVB-T2 pipes were announced, but none was selected.
    plp_required,
    /// @brief The platform cannot select the requested DVB-T2 pipe.
    plp_unsupported,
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
    case TunerError::plp_required:
        return "tuner.plp_required";
    case TunerError::plp_unsupported:
        return "tuner.plp_unsupported";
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

/// @brief Describes carriers found by a tuner that can read delivery descriptors.
class CarrierDiscovery {
public:
    virtual ~CarrierDiscovery() = default;

    /// @brief Gets the carrier actually reported by the last successful tune, or nothing.
    [[nodiscard]] virtual std::shared_ptr<const domain::Multiplex> actual_carrier() const = 0;

    /// @brief Gets the additional carriers described by the most recent scan read.
    [[nodiscard]] virtual std::vector<std::shared_ptr<const domain::Multiplex>> discovered_carriers() const = 0;

protected:
    CarrierDiscovery() = default;
};

} // namespace qvn::application
