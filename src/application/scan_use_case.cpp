#include "application/scan_use_case.hpp"

#include <utility>

namespace qvn::application {

ScanUseCase::ScanUseCase(const ChannelNumbering& numbering, std::function<void()> wait_while_busy)
    : numbering_(numbering), wait_while_busy_(std::move(wait_while_busy))
{
}

ScanReport ScanUseCase::scan(Tuner& tuner, std::span<const domain::Multiplex* const> carriers,
    const std::function<void(const ScanProgress&)>& on_progress) const
{
    ScanReport report;
    std::vector<ScannedService> found;
    for (std::size_t asked = 0; asked < carriers.size(); ++asked) {
        const domain::Multiplex& carrier = *carriers[asked];
        const MultiplexKey key = MultiplexKeyReader().read(carrier);
        if (report.interrupted) {
            report.skipped.push_back(SkippedCarrier{key, TunerError::gone});
            continue;
        }

        if (auto services = read(tuner, carrier)) {
            found.insert(found.end(), services->begin(), services->end());
        } else {
            report.skipped.push_back(SkippedCarrier{key, services.error()});
            report.interrupted = services.error() == TunerError::gone;
        }

        if (on_progress) {
            on_progress(ScanProgress{asked + 1, carriers.size(), found.size()});
        }
    }

    report.services = numbering_.number(found);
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