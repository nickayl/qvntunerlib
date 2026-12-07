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

namespace qvn::application {

/// @brief Scans the carriers of a device on a thread of its own and replaces the line-up with what it finds.
class ScanJob final : public ScanControl {
public:
    /// @brief Makes the tuner a scan reads through; called on the scanning thread, and the tuner dies there.
    using TunerFactory = std::function<std::unique_ptr<Tuner>(std::size_t tuner)>;

    /// @brief Initializes the job.
    /// @param scan The scan; it outlives this object.
    /// @param sharing The tuners; a scan reserves one nobody holds. It outlives this object.
    /// @param lineup The line-up replaced by a scan that completes with at least one service; it outlives this object.
    /// @param persistence The snapshot storage; it outlives this job.
    /// @param carriers The carriers asked.
    /// @param tuners Makes the tuner of an index.
    ScanJob(const ScanUseCase& scan, MultiplexSharing& sharing, Lineup& lineup, LineupPersistence& persistence,
        std::vector<std::shared_ptr<const domain::Multiplex>> carriers, TunerFactory tuners);

    /// @brief Stops a running scan after the carrier it is on and waits for it.
    ~ScanJob() override = default;

    /// @brief Starts a scan.
    /// @return Nothing once it is under way, or why it was not started.
    [[nodiscard]] std::expected<void, ScanStartError> start() override;

    /// @brief Gets where the scan stands.
    /// @return The status.
    [[nodiscard]] ScanStatus status() const override;

private:
    void run(std::stop_token stop, Lease<ScanClaim> lease);

    const ScanUseCase& scan_;
    MultiplexSharing& sharing_;
    Lineup& lineup_;
    LineupPersistence& persistence_;
    std::vector<std::shared_ptr<const domain::Multiplex>> carriers_;
    TunerFactory tuners_;
    mutable std::mutex mutex_;
    ScanStatus status_;
    // Last: joined before anything it reads is destroyed.
    std::jthread scanning_;
};

} // namespace qvn::application
