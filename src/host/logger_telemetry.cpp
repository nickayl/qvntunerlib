#include "host/logger_telemetry.hpp"

#include <string>

namespace qvn::host {

void LoggerTelemetry::report(application::TelemetryLevel level, std::string_view site, std::string_view message)
{
    const std::string location(site);
    const spdlog::source_loc source(location.c_str(), 1, "Telemetry");
    switch (level) {
    case application::TelemetryLevel::warning:
        logger_->log(source, spdlog::level::warn, "{}: {}", site, message);
        return;
    case application::TelemetryLevel::error:
        logger_->log(source, spdlog::level::err, "{}: {}", site, message);
        return;
    }
}

} // namespace qvn::host
