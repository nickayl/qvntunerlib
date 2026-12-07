#pragma once

#include <atomic>
#include <string_view>
#include "application/telemetry.hpp"

namespace qvn::testing {

/// @brief Counts telemetry reports in concurrent fixtures.
class RecordingTelemetry final : public application::Telemetry {
public:
    /// @inheritdoc
    void report(application::TelemetryLevel, std::string_view, std::string_view) override { ++count; }
    /// @brief Number of reports received.
    std::atomic<unsigned> count{0};
};

} // namespace qvn::testing
