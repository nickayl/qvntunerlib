#include "application/scan_job.hpp"

#include <stdexcept>
#include <algorithm>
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
    Telemetry& telemetry, std::vector<std::shared_ptr<const domain::Multiplex>> carriers, TunerFactory tuners, Clock clock, std::optional<ScanStartError> initial_refusal)
    : ScanJob(scan, sharing, lineup, persistence, telemetry, singleton_groups(std::move(carriers)), std::move(tuners), std::move(clock), initial_refusal) {}

ScanJob::ScanJob(const ScanUseCase& scan, MultiplexSharing& sharing, Lineup& lineup, LineupPersistence& persistence,
    Telemetry& telemetry, std::vector<CarrierAlternatives> groups, TunerFactory tuners, Clock clock, std::optional<ScanStartError> initial_refusal)
    : scan_(scan), sharing_(sharing), lineup_(lineup), persistence_(persistence), telemetry_(telemetry),
      configured_groups_(std::move(groups)), tuners_(std::move(tuners)), clock_(std::move(clock))
{
    status_.band = make_band(configured_groups_);
    status_.total = status_.band.size();
    status_.generation = persistence_.generation();
    status_.start_refusal = initial_refusal;
}

std::vector<ScanBandEntry> ScanJob::make_band(std::span<const CarrierAlternatives> groups) const
{
    std::vector<ScanBandEntry> result;
    result.reserve(groups.size());
    for (const auto& group : groups) { result.push_back({group.candidates().front()->frequency(), std::nullopt}); }
    return result;
}

std::expected<void, ScanStartError> ScanJob::start()
{
    const std::scoped_lock lock(mutex_);
    const auto refuse = [this](ScanStartError error) {
        status_.start_refusal = error;
        return std::unexpected(error);
    };
    if (status_.running) { return refuse(ScanStartError::already_running); }
    auto lease = sharing_.reserve();
    if (!lease) { return refuse(ScanStartError::tuner_busy); }
    const auto complete = lineup_.snapshot();
    const auto generation = persistence_.begin_scan(complete);
    if (!generation) { return refuse(scan_start_error(generation.error())); }
    status_.generation = *generation;
    const auto now = clock_();
    const bool fresh_checkpoint = interrupted_at_ && now >= *interrupted_at_ && now - *interrupted_at_ <= checkpoint_lifetime;
    const bool continuing = fresh_checkpoint && status_.outcome == ScanOutcome::interrupted && checkpoint_.next_group <= groups_.size();
    if (!continuing) {
        groups_ = configured_groups_;
        checkpoint_ = {};
    }
    auto band = continuing ? std::move(status_.band) : make_band(groups_);
    auto preview = continuing ? std::move(status_.preview) : std::vector<std::string>{};
    status_ = ScanStatus{true, checkpoint_.next_group, groups_.size(), checkpoint_.found.size(), status_.outcome,
        continuing ? std::optional(checkpoint_.next_group) : std::nullopt, checkpoint_.reported_issues(), std::move(band), std::move(preview), *generation};
    committing_ = false;
    try {
        scanning_ = std::jthread([this](std::stop_token stop, Lease<ScanClaim> held) { run(std::move(stop), std::move(held)); },
            std::move(*lease));
    } catch (const std::exception&) {
        status_.running = false;
        status_.outcome = ScanOutcome::interrupted;
        interrupted_at_ = now;
        telemetry_.report(TelemetryLevel::error, "scan.worker", "scan worker could not be created");
        return refuse(ScanStartError::worker_unavailable);
    }
    return {};
}

void ScanJob::request_stop() noexcept
{
    const std::scoped_lock lock(mutex_);
    if (status_.running && !committing_) { scanning_.request_stop(); }
}

void ScanJob::publish_progress(const ScanProgress& step)
{
    const std::scoped_lock lock(mutex_);
    if (groups_.size() < configured_groups_.size() || groups_.size() - configured_groups_.size() > ScanUseCase::max_discovered_groups
        || step.total != groups_.size() || step.asked < status_.asked || step.asked > status_.asked + 1
        || step.asked > step.total || step.services < status_.services || step.services > checkpoint_.found.size()
        || (step.asked == status_.asked && step.services != status_.services)) {
        throw std::logic_error("Scan progress violates the ordered band contract");
    }
    while (status_.band.size() < groups_.size()) {
        status_.band.push_back({groups_[status_.band.size()].candidates().front()->frequency(), std::nullopt});
    }
    if (step.asked > status_.asked) {
        status_.band[step.asked - 1].channels = step.services - status_.services;
    }
    for (std::size_t at = status_.services; at < step.services && status_.preview.size() < max_preview_names; ++at) {
        const auto& name = checkpoint_.found[at].name;
        std::size_t length = std::min(name.size(), max_preview_name_bytes);
        if (length < name.size()) {
            while (length != 0 && (static_cast<unsigned char>(name[length]) & 0xc0u) == 0x80u) { --length; }
        }
        const auto bounded = name.substr(0, length);
        if (!bounded.empty() && std::ranges::find(status_.preview, bounded) == status_.preview.end()) {
            status_.preview.push_back(bounded);
        }
    }
    status_.asked = step.asked;
    status_.total = status_.band.size();
    status_.services = step.services;
    status_.issues = checkpoint_.reported_issues();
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
        report = scan_.scan_groups(*tuner, groups_, checkpoint_, [this](const ScanProgress& step) { publish_progress(step); },
            [&stop, &lease] { return stop.stop_requested() || lease.revoked(); });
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
    {
        const std::scoped_lock lock(mutex_);
        report.interrupted = report.interrupted || stop.stop_requested();
        committing_ = !report.interrupted;
    }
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
    committing_ = false;
}

} // namespace qvn::application
