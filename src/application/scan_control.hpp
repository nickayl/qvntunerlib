#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>
#include "application/tuner.hpp"
#include <string_view>

namespace qvn::application {

/// @brief Names why a scan was not started.
enum class ScanStartError {
    /// @brief A scan is already running.
    already_running,
    /// @brief Every tuner is held by a viewer or a recording.
    tuner_busy,
    /// @brief The persisted generation cannot be advanced.
    generation_exhausted,
    /// @brief The next generation could not be persisted.
    persistence_refused,
    /// @brief The scan worker could not be created.
    worker_unavailable,
};

/// @brief Gets the stable code of a refusal to scan.
/// @param error The refusal.
/// @return The code.
[[nodiscard]] constexpr std::string_view code_of(ScanStartError error) noexcept
{
    switch (error) {
    case ScanStartError::already_running:
        return "scan.already_running";
    case ScanStartError::tuner_busy:
        return "tuner.busy";
    case ScanStartError::generation_exhausted: return "scan.generation_exhausted";
    case ScanStartError::persistence_refused: return "scan.persistence_refused";
    case ScanStartError::worker_unavailable: return "scan.worker_unavailable";
    }
    return "scan.unknown";
}

/// @brief Names how the last scan ended.
enum class ScanOutcome {
    /// @brief No scan has ended since the process started.
    none,
    /// @brief The line-up was replaced with what the scan found.
    completed,
    /// @brief The tuner left or was taken; the line-up was kept.
    interrupted,
    /// @brief No service was found; the line-up was kept.
    nothing_found,
};

/// @brief Gets the stable code of an outcome.
/// @param outcome The outcome.
/// @return The code.
[[nodiscard]] constexpr std::string_view code_of(ScanOutcome outcome) noexcept
{
    switch (outcome) {
    case ScanOutcome::none:
        return "none";
    case ScanOutcome::completed:
        return "completed";
    case ScanOutcome::interrupted:
        return "interrupted";
    case ScanOutcome::nothing_found:
        return "nothing_found";
    }
    return "unknown";
}

/// @brief A failed carrier group and its last attempted candidate.
struct ScanIssue {
    /// @brief The exact candidate that failed.
    MultiplexKey multiplex;
    /// @brief The reason it gave no services.
    TunerError reason;
};

/// @brief One ordered carrier group in the scan-band display.
struct ScanBandEntry {
    /// @brief Frequency of the requested group.
    domain::Frequency frequency;
    /// @brief Services read by this group, or no value while it is pending.
    std::optional<std::size_t> channels;
    /// @brief Compares the frequency and its observed result.
    friend bool operator==(const ScanBandEntry&, const ScanBandEntry&) = default;
};

/// @brief Describes where a scan stands.
struct ScanStatus {
    /// @brief Whether a scan is running.
    bool running = false;
    /// @brief The carrier groups consumed so far by the running or last scan.
    std::size_t asked = 0;
    /// @brief The carrier groups that scan has to ask, including discovered groups.
    std::size_t total = 0;
    /// @brief The services it has found.
    std::size_t services = 0;
    /// @brief How the last scan that ended did so.
    ScanOutcome outcome = ScanOutcome::none;
    /// @brief The count of groups consumed before this resumed attempt, if resumed.
    std::optional<std::size_t> resumed_from{};
    /// @brief Issues of consumed groups and the pending interrupted candidate.
    std::vector<ScanIssue> issues{};
    /// @brief Ordered configured and discovered groups; the first pending group is being asked while running.
    std::vector<ScanBandEntry> band{};
    /// @brief The first distinct nonempty service names observed, in reception order.
    std::vector<std::string> preview{};
    /// @brief The generation reserved for the running or most recent accepted scan.
    std::uint64_t generation = 0;
    /// @brief The refusal of the last attempted start, if it was not accepted.
    std::optional<ScanStartError> start_refusal{};
};

/// @brief Starts scans and says where they stand.
class ScanControl {
public:
    virtual ~ScanControl() = default;

    /// @brief Starts a scan that runs on its own.
    /// @return Nothing once the scan is under way, or why it was not started.
    [[nodiscard]] virtual std::expected<void, ScanStartError> start() = 0;

    /// @brief Requests cancellation without waiting; does nothing when no scan can be cancelled.
    virtual void request_stop() noexcept = 0;

    /// @brief Gets where the scan stands.
    /// @return The status, read at once.
    [[nodiscard]] virtual ScanStatus status() const = 0;
};

} // namespace qvn::application
