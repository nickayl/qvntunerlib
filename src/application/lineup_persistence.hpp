#pragma once

#include <span>
#include <expected>
#include <string>
#include <vector>

#include "application/lineup.hpp"

namespace qvn::application {

/// @brief Stores and restores complete channel-to-carrier mappings.
class LineupPersistence {
public:
    virtual ~LineupPersistence() = default;
    LineupPersistence(const LineupPersistence&) = delete;
    LineupPersistence& operator=(const LineupPersistence&) = delete;

    /// @brief Loads the last complete snapshot, reporting storage refusals through its adapter.
    /// @return The saved channels, or an empty vector when no valid snapshot is available.
    [[nodiscard]] virtual std::vector<Channel> load() noexcept = 0;

    /// @brief Saves a complete successful scan; storage refusal does not invalidate the scan.
    /// @param channels The numbered channels and their carriers.
    /// @return Success or a named storage refusal.
    [[nodiscard]] virtual std::expected<void, std::string> save(std::span<const Channel> channels) noexcept = 0;

protected:
    LineupPersistence() = default;
};

/// @brief Disables persistence when the host has no data directory.
class DisabledLineupPersistence final : public LineupPersistence {
public:
    /// @inheritdoc
    [[nodiscard]] std::vector<Channel> load() noexcept override { return {}; }
    /// @inheritdoc
    [[nodiscard]] std::expected<void, std::string> save(std::span<const Channel>) noexcept override { return {}; }
};

} // namespace qvn::application
