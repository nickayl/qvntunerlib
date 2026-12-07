#include "application/scan_use_case.hpp"

#include <optional>
#include <set>
#include <utility>

namespace qvn::application {

std::expected<ReceivedService, ReceivedServiceError> received_service(NumberedService service)
{
    if (!service.service.carrier) { return std::unexpected(ReceivedServiceError::missing_carrier); }
    const auto carrier = *service.service.carrier;
    return ReceivedService{std::move(service), carrier};
}

ScanUseCase::ScanUseCase(const ChannelNumbering& numbering, std::function<void()> wait_while_busy)
    : numbering_(numbering), wait_while_busy_(std::move(wait_while_busy)) {}

ScanReport ScanUseCase::scan(Tuner& tuner, std::span<const domain::Multiplex* const> carriers,
    const std::function<void(const ScanProgress&)>& on_progress, const std::function<bool()>& stop) const
{
    std::vector<CarrierAlternatives> groups;
    groups.reserve(carriers.size());
    for (const auto* carrier : carriers) {
        groups.emplace_back(std::shared_ptr<const domain::Multiplex>(std::shared_ptr<void>{}, carrier));
    }
    ScanCheckpoint checkpoint;
    return scan_groups(tuner, groups, checkpoint, on_progress, stop);
}

ScanReport ScanUseCase::scan_groups(Tuner& tuner, std::vector<CarrierAlternatives>& groups, ScanCheckpoint& checkpoint,
    const std::function<void(const ScanProgress&)>& on_progress, const std::function<bool()>& stop) const
{
    ScanReport report;
    MultiplexKeyReader reader;
    const auto* discovery = dynamic_cast<const CarrierDiscovery*>(&tuner);
    std::set<MultiplexKey> known;
    for (const auto& group : groups) {
        for (const auto& candidate : group.candidates()) { known.insert(reader.read(*candidate)); }
    }
    std::optional<TunerError> halted;
    while (checkpoint.next_group < groups.size()) {
        if (stop && stop()) { halted = TunerError::busy; break; }
        std::optional<ScanIssue> issue;
        std::vector<std::shared_ptr<const domain::Multiplex>> discovered;
        for (const auto& candidate : groups[checkpoint.next_group].candidates()) {
            if (stop && stop()) { halted = TunerError::busy; break; }
            const auto locked = tune(tuner, *candidate, stop);
            if (stop && stop()) { halted = TunerError::busy; break; }
            if (!locked) {
                issue = ScanIssue{reader.read(*candidate), locked.error()};
                if (locked.error() == TunerError::gone) { halted = TunerError::gone; break; }
                continue;
            }
            auto services = tuner.read_services();
            if (stop && stop()) { halted = TunerError::busy; break; }
            auto actual = discovery ? discovery->actual_carrier() : nullptr;
            const auto selected = actual && actual->frequency() == candidate->frequency() ? actual : candidate;
            const auto key = reader.read(*selected);
            known.insert(key);
            if (services) {
                issue.reset();
                checkpoint.locked_carriers.push_back(selected);
                for (auto& service : *services) {
                    service.carrier = key;
                    checkpoint.found.push_back(std::move(service));
                }
            } else {
                issue = ScanIssue{key, services.error()};
                if (services.error() == TunerError::gone) { halted = TunerError::gone; }
            }
            if (discovery && halted != TunerError::gone) { discovered = discovery->discovered_carriers(); }
            break;
        }
        if (halted) {
            if (halted == TunerError::gone && issue) { checkpoint.pending_issue = issue; }
            if (on_progress) { on_progress({checkpoint.next_group, groups.size(), checkpoint.found.size()}); }
            break;
        }
        checkpoint.pending_issue.reset();
        if (issue) { checkpoint.issues.push_back(*issue); }
        ++checkpoint.next_group;

        for (auto& candidate : discovered) {
            if (!candidate || known.contains(reader.read(*candidate))) { continue; }
            if (checkpoint.discovered_groups == max_discovered_groups) {
                if (!checkpoint.discovery_limited) {
                    report.discovery_truncated = true;
                    checkpoint.discovery_limited = true;
                }
                break;
            }
            known.insert(reader.read(*candidate));
            groups.emplace_back(std::move(candidate));
            ++checkpoint.discovered_groups;
        }
        if (on_progress) { on_progress({checkpoint.next_group, groups.size(), checkpoint.found.size()}); }
    }

    report.interrupted = halted.has_value();
    report.skipped = checkpoint.reported_issues();
    if (halted) {
        for (std::size_t at = checkpoint.next_group + (checkpoint.pending_issue ? 1 : 0); at < groups.size(); ++at) {
            report.skipped.push_back({reader.read(*groups[at].candidates().front()), *halted});
        }
    }
    for (auto& numbered : numbering_.number(checkpoint.found)) {
        auto received = received_service(std::move(numbered));
        if (received) { report.services.push_back(std::move(*received)); }
        else { ++report.discarded; }
    }
    return report;
}

std::expected<void, TunerError> ScanUseCase::tune(Tuner& tuner, const domain::Multiplex& carrier,
    const std::function<bool()>& stop) const
{
    for (int attempt = 0;; ++attempt) {
        if (stop && stop()) { return std::unexpected(TunerError::busy); }
        auto locked = tuner.tune(carrier);
        if (locked || locked.error() != TunerError::busy || attempt == busy_retries) { return locked; }
        wait_while_busy_();
    }
}

} // namespace qvn::application
