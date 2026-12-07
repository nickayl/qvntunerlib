#pragma once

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

/// @brief Scans carrier groups on a separate thread and retains a checkpoint when interrupted.
class ScanJob final : public ScanControl {
public:
    /// @brief Makes the tuner on the scanning thread; it is destroyed there.
    using TunerFactory = std::function<std::unique_ptr<Tuner>(std::size_t tuner)>;

    /// @brief Makes a scan of explicit carriers, each as a group of one.
    ScanJob(const ScanUseCase& scan, MultiplexSharing& sharing, Lineup& lineup, LineupPersistence& persistence,
        Telemetry& telemetry, std::vector<std::shared_ptr<const domain::Multiplex>> carriers, TunerFactory tuners);

    /// @brief Initializes the grouped scan job; the application roles outlive the job.
    /// @param scan The scan use case.
    /// @param sharing The tuner reservation.
    /// @param lineup The last complete lineup.
    /// @param persistence The storage of complete scan snapshots.
    /// @param telemetry The receiver of storage refusals and scan faults.
    /// @param groups The ordered carrier alternatives.
    /// @param tuners The tuner factory.
    ScanJob(const ScanUseCase& scan, MultiplexSharing& sharing, Lineup& lineup, LineupPersistence& persistence,
        Telemetry& telemetry, std::vector<CarrierAlternatives> groups, TunerFactory tuners);

    /// @brief Stops a running scan and joins its thread.
    ~ScanJob() override = default;

    /// @brief Starts a new scan, or resumes the next pending group on interruption.
    [[nodiscard]] std::expected<void, ScanStartError> start() override;

    /// @brief Gets a snapshot of the scan state without waiting for its tuner.
    [[nodiscard]] ScanStatus status() const override;

private:
    void run(std::stop_token stop, Lease<ScanClaim> lease);

    const ScanUseCase& scan_;
    MultiplexSharing& sharing_;
    Lineup& lineup_;
    LineupPersistence& persistence_;
    Telemetry& telemetry_;
    const std::vector<CarrierAlternatives> configured_groups_;
    std::vector<CarrierAlternatives> groups_;
    ScanCheckpoint checkpoint_;
    TunerFactory tuners_;
    mutable std::mutex mutex_;
    ScanStatus status_;
    // Last: joined before anything it reads is destroyed.
    std::jthread scanning_;
};

} // namespace qvn::application
