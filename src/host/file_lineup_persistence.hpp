#pragma once

#include <filesystem>
#include <memory>
#include <mutex>
#include <set>

#include <spdlog/logger.h>

#include "application/lineup_persistence.hpp"

namespace qvn::host {

/// @brief Stores versioned line-ups in one atomic, bounded JSON snapshot.
class FileLineupPersistence final : public application::LineupPersistence {
public:
    /// @brief Opens a data-directory-backed store.
    /// @param directory The host's data directory.
    /// @param logger Receives named storage refusals without file paths or channel names.
    FileLineupPersistence(std::filesystem::path directory, std::shared_ptr<spdlog::logger> logger);

    /// @inheritdoc
    [[nodiscard]] std::vector<application::Channel> load() noexcept override;
    /// @inheritdoc
    [[nodiscard]] std::expected<void, std::string> save(std::span<const application::Channel> channels) noexcept override;

private:
    void warn_once(std::string_view reason);
    [[nodiscard]] bool reject_file();

    std::filesystem::path path_;
    std::shared_ptr<spdlog::logger> logger_;
    std::mutex mutex_;
    std::set<std::string> warned_;
};

} // namespace qvn::host
