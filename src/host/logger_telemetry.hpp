#pragma once

#include <memory>

#include <spdlog/logger.h>

#include "application/telemetry.hpp"

namespace qvn::host {

/// @brief Sends application conditions through the host's logging pipeline.
class LoggerTelemetry final : public application::Telemetry {
public:
    /// @brief Binds the application role to the running host's logger.
    /// @param logger The logger receiving condition sites and messages.
    explicit LoggerTelemetry(std::shared_ptr<spdlog::logger> logger) : logger_(std::move(logger)) {}

    /// @inheritdoc
    void report(application::TelemetryLevel level, std::string_view site, std::string_view message) override;

private:
    std::shared_ptr<spdlog::logger> logger_;
};

} // namespace qvn::host
