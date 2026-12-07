#pragma once

#include <expected>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>

#include <sentry.h>
#include <spdlog/sinks/base_sink.h>

#include "application/telemetry.hpp"

namespace qvn::host {

/// @brief Owns the single transport-only SDK session and reports privacy-safe condition identifiers.
class SentryTelemetry final : public application::Telemetry {
public:
    /// @brief Initializes the SDK with its crash backend disabled and no default endpoint.
    /// @param dsn Explicit opt-in endpoint.
    /// @param database Writable SDK state directory, created by the caller.
    /// @param temporary Whether the owned state directory is temporary.
    /// @param transport Optional independently controlled transport, owned by the SDK after initialization.
    /// @return The running session or an initialization refusal.
    [[nodiscard]] static std::expected<std::unique_ptr<SentryTelemetry>, std::string> open(std::string_view dsn,
        std::filesystem::path database, bool temporary, sentry_transport_t* transport = nullptr);

    ~SentryTelemetry() override;
    /// @inheritdoc
    void report(application::TelemetryLevel level, std::string_view site, std::string_view message) override;

private:
    SentryTelemetry(std::filesystem::path database, bool temporary);
    std::filesystem::path database_;
    bool temporary_;
};

/// @brief Converts admitted warning/error log records into the external Telemetry role.
class SentryLogSink final : public spdlog::sinks::base_sink<std::mutex> {
public:
    /// @brief Takes the running telemetry session.
    /// @param telemetry The session owned by the sink.
    explicit SentryLogSink(std::unique_ptr<application::Telemetry> telemetry);
protected:
    /// @inheritdoc
    void sink_it_(const spdlog::details::log_msg& message) override;
    /// @inheritdoc
    void flush_() override;
private:
    std::unique_ptr<application::Telemetry> telemetry_;
};

} // namespace qvn::host
