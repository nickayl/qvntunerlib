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
            for (auto& service : *services) {
                service.carrier = key;
                found.push_back(std::move(service));
            }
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
        const MultiplexKey multiplex = numbered.service.carrier.value();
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
