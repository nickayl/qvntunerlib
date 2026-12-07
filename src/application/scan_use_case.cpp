#include "application/scan_use_case.hpp"

#include <algorithm>
#include <optional>
#include <utility>

namespace qvn::application {

ScanUseCase::ScanUseCase(const ChannelNumbering& numbering, std::function<void()> wait_while_busy)
    : numbering_(numbering), wait_while_busy_(std::move(wait_while_busy))
{
}

ScanReport ScanUseCase::scan(Tuner& tuner, std::span<const domain::Multiplex* const> carriers,
    const std::function<void(const ScanProgress&)>& on_progress, const std::function<bool()>& stop) const
{
    ScanReport report;
    std::optional<TunerError> stopped_by;
    std::vector<ScannedService> found;
    std::vector<MultiplexKey> carried_by;
    for (std::size_t asked = 0; asked < carriers.size(); ++asked) {
        const domain::Multiplex& carrier = *carriers[asked];
        const MultiplexKey key = MultiplexKeyReader().read(carrier);
        if (!stopped_by && stop && stop()) {
            stopped_by = TunerError::busy;
            report.interrupted = true;
        }
        if (stopped_by) {
            report.skipped.push_back(SkippedCarrier{key, *stopped_by});
            continue;
        }

        if (auto services = read(tuner, carrier)) {
            found.insert(found.end(), services->begin(), services->end());
            carried_by.insert(carried_by.end(), services->size(), key);
        } else {
            report.skipped.push_back(SkippedCarrier{key, services.error()});
            if (services.error() == TunerError::gone) {
                stopped_by = TunerError::gone;
                report.interrupted = true;
            }
        }

        if (on_progress) {
            on_progress(ScanProgress{asked + 1, carriers.size(), found.size()});
        }
    }

    for (NumberedService& numbered : numbering_.number(found)) {
        const auto first = std::ranges::find_if(found, [&numbered](const ScannedService& each) {
            return each.original_network == numbered.service.original_network
                && each.transport_stream == numbered.service.transport_stream && each.service == numbered.service.service;
        });
        // Numbering only hands back services it was given.
        const MultiplexKey multiplex = carried_by[static_cast<std::size_t>(first - found.begin())];
        report.services.push_back(ReceivedService{std::move(numbered), multiplex});
    }
    return report;
}

std::expected<std::vector<ScannedService>, TunerError> ScanUseCase::read(Tuner& tuner, const domain::Multiplex& carrier) const
{
    for (int attempt = 0;; ++attempt) {
        auto locked = tuner.tune(carrier);
        if (locked) {
            return tuner.read_services();
        }
        if (locked.error() != TunerError::busy || attempt == busy_retries) {
            return std::unexpected(locked.error());
        }
        wait_while_busy_();
    }
}

} // namespace qvn::application