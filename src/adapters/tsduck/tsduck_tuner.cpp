#include "adapters/tsduck/tsduck_tuner.hpp"

#include <utility>

#include "adapters/tsduck/tsduck_session.hpp"
#include "tsService.h"
#include "tsTSScanner.h"

namespace qvn::adapters {

using application::TunerError;

TsduckTuner::TsduckTuner(std::string device, std::chrono::milliseconds lock_wait)
    : session_(std::make_unique<TsduckSession>(std::move(device), lock_wait))
{
}

TsduckTuner::~TsduckTuner() = default;

std::expected<void, TunerError> TsduckTuner::tune(const domain::Multiplex& multiplex)
{
    return session_->tune(multiplex);
}

std::expected<std::vector<application::ScannedService>, TunerError> TsduckTuner::read_services()
{
    session_->clear_failure();
    const ts::TSScanner scanner(session_->duck(), session_->tuner(), session_->lock_wait());
    ts::ServiceList listed;
    if (!scanner.getServices(listed)) {
        return std::unexpected(session_->last_failure().empty() ? TunerError::no_signal : session_->failure_reason());
    }

    std::vector<application::ScannedService> services;
    for (const ts::Service& each : listed) {
        const auto lcn = each.hasLCN() ? domain::Lcn::from(each.getLCN()) : std::unexpected(domain::ValueError::below_range);
        services.push_back(application::ScannedService{each.getONId(), each.getTSId(), domain::ServiceId(each.getId()),
            lcn ? std::optional(*lcn) : std::nullopt, each.getName().toUTF8()});
    }
    return services;
}

const std::string& TsduckTuner::last_failure() const noexcept
{
    return session_->last_failure();
}

} // namespace qvn::adapters