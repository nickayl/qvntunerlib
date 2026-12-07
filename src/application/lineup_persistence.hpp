#pragma once

#include <atomic>
#include <cstdint>
#include <limits>
#include <span>
#include <expected>
#include <string>
#include <vector>

#include "application/lineup.hpp"

namespace qvn::application {

/// @brief Names why a scan generation could not be reserved.
enum class ScanGenerationError {
    /// @brief The unsigned generation counter cannot advance further.
    exhausted,
    /// @brief The next generation could not be committed to storage.
    storage_refused,
};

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

    /// @brief Gets the last accepted scan generation.
    /// @return The generation, zero before the first accepted start.
    [[nodiscard]] virtual std::uint64_t generation() const noexcept = 0;

    /// @brief Reserves the next generation with the current complete mapping.
    /// @param channels The current complete line-up; it may be empty.
    /// @return The committed generation, or a named refusal without advancing it.
    [[nodiscard]] virtual std::expected<std::uint64_t, ScanGenerationError> begin_scan(std::span<const Channel> channels) noexcept = 0;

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
    /// @inheritdoc
    [[nodiscard]] std::uint64_t generation() const noexcept override { return generation_.load(); }
    /// @inheritdoc
    [[nodiscard]] std::expected<std::uint64_t, ScanGenerationError> begin_scan(std::span<const Channel>) noexcept override
    {
        auto current = generation_.load();
        for (;;) {
            if (current == (std::numeric_limits<std::uint64_t>::max)()) {
                return std::unexpected(ScanGenerationError::exhausted);
            }
            if (generation_.compare_exchange_weak(current, current + 1)) {
                return current + 1;
            }
        }
    }
private:
    std::atomic<std::uint64_t> generation_{0};
};

} // namespace qvn::application
