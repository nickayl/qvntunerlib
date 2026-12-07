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
    /// @inheritdoc
    [[nodiscard]] std::uint64_t generation() const noexcept override;
    /// @inheritdoc
    [[nodiscard]] std::expected<std::uint64_t, application::ScanGenerationError> begin_scan(std::span<const application::Channel> channels) noexcept override;

private:
    [[nodiscard]] std::expected<void, std::string> persist(std::span<const application::Channel> channels, std::uint64_t generation) noexcept;
    void warn_once(std::string_view reason);
    [[nodiscard]] bool reject_file();

    std::filesystem::path path_;
    std::shared_ptr<spdlog::logger> logger_;
    mutable std::mutex mutex_;
    std::uint64_t generation_ = 0;
    std::set<std::string> warned_;
};

} // namespace qvn::host
