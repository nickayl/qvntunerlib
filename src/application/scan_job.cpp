#include "application/scan_job.hpp"

#include <stdexcept>
#include <typeinfo>
#include <utility>

#include "application/lineup_assembler.hpp"

namespace qvn::application {
namespace {

std::vector<CarrierAlternatives> singleton_groups(std::vector<std::shared_ptr<const domain::Multiplex>> carriers)
{
    std::vector<CarrierAlternatives> groups;
    groups.reserve(carriers.size());
    for (auto& carrier : carriers) { groups.emplace_back(std::move(carrier)); }
    return groups;
}

} // namespace

ScanJob::ScanJob(const ScanUseCase& scan, MultiplexSharing& sharing, Lineup& lineup, LineupPersistence& persistence,
    Telemetry& telemetry, std::vector<std::shared_ptr<const domain::Multiplex>> carriers, TunerFactory tuners, Clock clock)
    : ScanJob(scan, sharing, lineup, persistence, telemetry, singleton_groups(std::move(carriers)), std::move(tuners), std::move(clock)) {}

ScanJob::ScanJob(const ScanUseCase& scan, MultiplexSharing& sharing, Lineup& lineup, LineupPersistence& persistence,
    Telemetry& telemetry, std::vector<CarrierAlternatives> groups, TunerFactory tuners, Clock clock)
    : scan_(scan), sharing_(sharing), lineup_(lineup), persistence_(persistence), telemetry_(telemetry),
      configured_groups_(std::move(groups)), tuners_(std::move(tuners)), clock_(std::move(clock)) {}

std::expected<void, ScanStartError> ScanJob::start()
{
    const std::scoped_lock lock(mutex_);
    if (status_.running) { return std::unexpected(ScanStartError::already_running); }
    auto lease = sharing_.reserve();
    if (!lease) { return std::unexpected(ScanStartError::tuner_busy); }
    const auto now = clock_();
    const bool fresh_checkpoint = interrupted_at_ && now >= *interrupted_at_ && now - *interrupted_at_ <= checkpoint_lifetime;
    const bool continuing = fresh_checkpoint && status_.outcome == ScanOutcome::interrupted && checkpoint_.next_group < groups_.size();
    if (!continuing) {
        groups_ = configured_groups_;
        checkpoint_ = {};
    }
    status_ = ScanStatus{true, checkpoint_.next_group, groups_.size(), checkpoint_.found.size(), status_.outcome,
        continuing ? std::optional(checkpoint_.next_group) : std::nullopt, checkpoint_.reported_issues()};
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
    ScanReport report;
    try {
        const std::unique_ptr<Tuner> tuner = tuners_(lease.tuner());
        if (!tuner) { throw std::runtime_error("Missing tuner"); }
        report = scan_.scan_groups(*tuner, groups_, checkpoint_, [this](const ScanProgress& step) {
            const std::scoped_lock lock(mutex_);
            status_.asked = step.asked;
            status_.total = step.total;
            status_.services = step.services;
            status_.issues = checkpoint_.reported_issues();
        }, [&stop, &lease] { return stop.stop_requested() || lease.revoked(); });
        report.interrupted = report.interrupted || stop.stop_requested() || lease.revoked();
    } catch (const std::exception& error) {
        report.interrupted = true;
        telemetry_.report(TelemetryLevel::error, "scan.receive", std::string("Scan reception failed: ") + typeid(error).name());
    }
    // Close the tuner before releasing its reservation.
    { const Lease<ScanClaim> done = std::move(lease); }
    if (report.discarded != 0) {
        telemetry_.report(TelemetryLevel::error, "scan.carrier", "Numbered service had no carrier");
    }
    if (report.discovery_truncated) {
        telemetry_.report(TelemetryLevel::warning, "scan.discovery", "Discovered carrier limit reached");
    }

    ScanOutcome outcome = ScanOutcome::interrupted;
    if (!report.interrupted) {
        auto channels = LineupAssembler().assemble(report, checkpoint_.locked_carriers);
        outcome = channels.empty() ? ScanOutcome::nothing_found : ScanOutcome::completed;
        if (!channels.empty()) {
            if (const auto saved = persistence_.save(channels); !saved) {
                telemetry_.report(TelemetryLevel::warning, "scan.persistence", saved.error());
            }
            lineup_.replace(std::move(channels));
        }
    }
    const std::scoped_lock lock(mutex_);
    interrupted_at_ = outcome == ScanOutcome::interrupted ? std::optional(clock_()) : std::nullopt;
    status_.running = false;
    status_.outcome = outcome;
}

} // namespace qvn::application
