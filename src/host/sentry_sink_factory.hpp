#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include <spdlog/common.h>

namespace qvn::host {

/// @brief Selects the optional external telemetry sink without changing the host's logging pipeline.
class SentrySinkFactory final {
public:
    /// @brief Opens telemetry only with an explicit DSN.
    /// @param dsn The opt-in endpoint; empty disables telemetry.
    /// @param data The host data directory, or empty for temporary SDK state.
    /// @return A sink, an empty pointer if disabled, or a named initialization refusal.
    [[nodiscard]] std::expected<spdlog::sink_ptr, std::string> open(std::string_view dsn, const std::filesystem::path& data) const;
};

} // namespace qvn::host
