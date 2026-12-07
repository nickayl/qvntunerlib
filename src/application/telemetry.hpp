#pragma once

#include <string_view>

namespace qvn::application {

/// @brief Names how much a reported condition matters outside the process.
enum class TelemetryLevel {
    /// @brief An anomaly the device recovered from.
    warning,
    /// @brief A failure that ended an operation.
    error,
};

/// @brief Carries conditions worth knowing outside the process; it never carries what identifies a person.
class Telemetry {
public:
    virtual ~Telemetry() = default;
    Telemetry(const Telemetry&) = delete;
    Telemetry& operator=(const Telemetry&) = delete;

    /// @brief Reports a condition.
    /// @param level How much it matters.
    /// @param site A constant naming where it arose.
    /// @param message What happened, with no path, address or name of a person.
    virtual void report(TelemetryLevel level, std::string_view site, std::string_view message) = 0;

protected:
    Telemetry() = default;
};

} // namespace qvn::application