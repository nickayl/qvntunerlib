#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "application/lineup.hpp"
#include "application/lineup_persistence.hpp"
#include "application/multiplex_sharing.hpp"
#include "application/scan_control.hpp"
#include "application/scan_use_case.hpp"
#include "application/telemetry.hpp"

namespace qvn::application {

/// @brief Converts a durable generation refusal to the scan-start contract.
/// @param error The storage or counter refusal.
/// @return The named scan-start refusal.
[[nodiscard]] constexpr ScanStartError scan_start_error(ScanGenerationError error) noexcept
{
    switch (error) {
    case ScanGenerationError::exhausted: return ScanStartError::generation_exhausted;
    case ScanGenerationError::storage_refused: return ScanStartError::persistence_refused;
    }
    return ScanStartError::persistence_refused;
}

/// @brief Scans carrier groups on a separate thread and retains a checkpoint when interrupted.
class ScanJob final : public ScanControl {
public:
    /// @brief Makes the tuner on the scanning thread; it is destroyed there.
    using TunerFactory = std::function<std::unique_ptr<Tuner>(std::size_t tuner)>;
    /// @brief Supplies monotonic time for checkpoint validity.
    using Clock = std::function<std::chrono::steady_clock::time_point()>;
    /// @brief The maximum age of an interrupted scan that can be resumed.
    static constexpr auto checkpoint_lifetime = std::chrono::minutes(15);
    /// @brief Most distinct service names in a progress preview.
    static constexpr std::size_t max_preview_names = 12;
    /// @brief Maximum UTF-8 bytes retained per preview name.
    static constexpr std::size_t max_preview_name_bytes = 128;

    /// @brief Makes a scan of explicit carriers, each as a group of one.
    /// @param scan The scan use case.
    /// @param sharing The tuner reservation.
    /// @param lineup The last complete line-up.
    /// @param persistence The snapshot and generation store.
    /// @param telemetry The receiver of refusals and scan faults.
    /// @param carriers The explicit carriers.
    /// @param tuners The tuner factory.
    /// @param clock The monotonic checkpoint clock.
    /// @param initial_refusal The refused initial scan, if any.
    ScanJob(const ScanUseCase& scan, MultiplexSharing& sharing, Lineup& lineup, LineupPersistence& persistence,
        Telemetry& telemetry, std::vector<std::shared_ptr<const domain::Multiplex>> carriers, TunerFactory tuners, Clock clock = std::chrono::steady_clock::now, std::optional<ScanStartError> initial_refusal = std::nullopt);

    /// @brief Initializes the grouped scan job; the application roles outlive the job.
    /// @param scan The scan use case.
    /// @param sharing The tuner reservation.
    /// @param lineup The last complete lineup.
    /// @param persistence The storage of complete scan snapshots.
    /// @param telemetry The receiver of storage refusals and scan faults.
    /// @param groups The ordered carrier alternatives.
    /// @param tuners The tuner factory.
    /// @param clock The monotonic clock used to expire stale checkpoints.
    /// @param initial_refusal A refused standalone initial scan, if any.
    ScanJob(const ScanUseCase& scan, MultiplexSharing& sharing, Lineup& lineup, LineupPersistence& persistence,
        Telemetry& telemetry, std::vector<CarrierAlternatives> groups, TunerFactory tuners, Clock clock = std::chrono::steady_clock::now, std::optional<ScanStartError> initial_refusal = std::nullopt);

    /// @brief Stops a running scan and joins its thread.
    ~ScanJob() override = default;

    /// @brief Starts a new scan, or resumes the next pending group on interruption.
    [[nodiscard]] std::expected<void, ScanStartError> start() override;

    /// @inheritdoc
    void request_stop() noexcept override;

    /// @brief Gets a snapshot of the scan state without waiting for its tuner.
    [[nodiscard]] ScanStatus status() const override;

private:
    void run(std::stop_token stop, Lease<ScanClaim> lease);
    [[nodiscard]] std::vector<ScanBandEntry> make_band(std::span<const CarrierAlternatives> groups) const;
    void publish_progress(const ScanProgress& step);

    const ScanUseCase& scan_;
    MultiplexSharing& sharing_;
    Lineup& lineup_;
    LineupPersistence& persistence_;
    Telemetry& telemetry_;
    const std::vector<CarrierAlternatives> configured_groups_;
    std::vector<CarrierAlternatives> groups_;
    ScanCheckpoint checkpoint_;
    TunerFactory tuners_;
    Clock clock_;
    std::optional<std::chrono::steady_clock::time_point> interrupted_at_;
    mutable std::mutex mutex_;
    ScanStatus status_;
    bool committing_ = false;
    // Last: joined before anything it reads is destroyed.
    std::jthread scanning_;
};

} // namespace qvn::application
