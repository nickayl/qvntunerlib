#include "application/scan_job.hpp"

#include <utility>

#include "application/lineup_assembler.hpp"

namespace qvn::application {

ScanJob::ScanJob(const ScanUseCase& scan, MultiplexSharing& sharing, Lineup& lineup, LineupPersistence& persistence,
    std::vector<std::shared_ptr<const domain::Multiplex>> carriers, TunerFactory tuners)
    : scan_(scan), sharing_(sharing), lineup_(lineup), persistence_(persistence), carriers_(std::move(carriers)), tuners_(std::move(tuners))
{
}

std::expected<void, ScanStartError> ScanJob::start()
{
    const std::scoped_lock lock(mutex_);
    if (status_.running) {
        return std::unexpected(ScanStartError::already_running);
    }
    auto lease = sharing_.reserve();
    if (!lease) {
        return std::unexpected(ScanStartError::tuner_busy);
    }

    status_ = ScanStatus{true, 0, carriers_.size(), 0, status_.outcome};
    // The thread before has set running to false: joining it here does not wait on this lock.
    scanning_ = std::jthread([this](std::stop_token stop, Lease<ScanClaim> held) { run(std::move(stop), std::move(held)); },
        std::move(*lease));
    return {};
}

ScanStatus ScanJob::status() const
{
    const std::scoped_lock lock(mutex_);
    return status_;
}

void ScanJob::run(std::stop_token stop, Lease<ScanClaim> lease)
{
    std::vector<const domain::Multiplex*> asked;
    for (const auto& carrier : carriers_) {
        asked.push_back(carrier.get());
    }

    ScanReport report;
    {
        const std::unique_ptr<Tuner> tuner = tuners_(lease.tuner());
        report = scan_.scan(
            *tuner, asked,
            [this](const ScanProgress& step) {
                const std::scoped_lock lock(mutex_);
                status_.asked = step.asked;
                status_.services = step.services;
            },
            [&stop, &lease] { return stop.stop_requested() || lease.revoked(); });
        report.interrupted = report.interrupted || stop.stop_requested() || lease.revoked();
    }

    // The tuner is closed before another holder is given it.
    { const Lease<ScanClaim> done = std::move(lease); }

    ScanOutcome outcome = ScanOutcome::interrupted;
    if (!report.interrupted) {
        auto channels = LineupAssembler().assemble(report, carriers_);
        outcome = channels.empty() ? ScanOutcome::nothing_found : ScanOutcome::completed;
        if (!channels.empty()) {
            try { persistence_.save(channels); } catch (...) {}
            lineup_.replace(std::move(channels));
        }
    }

    const std::scoped_lock lock(mutex_);
    status_.running = false;
    status_.outcome = outcome;
}

} // namespace qvn::application
