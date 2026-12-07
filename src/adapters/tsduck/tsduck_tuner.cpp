#include "adapters/tsduck/tsduck_tuner.hpp"

#include <utility>

#include "adapters/tsduck/tsduck_session.hpp"
#include "adapters/tsduck/tsduck_carrier_wire.hpp"
#include "adapters/tsduck/nit_carrier_reader.hpp"
#include "adapters/tsduck/tsduck_platform.hpp"
#include "tsService.h"
#include "tsTSScanner.h"

namespace qvn::adapters {

using application::TunerError;

TsduckTuner::TsduckTuner(std::string device, std::chrono::milliseconds lock_wait, const TsduckPlatform& platform)
    : session_(std::make_unique<TsduckSession>(std::move(device), lock_wait, platform))
{
}

TsduckTuner::~TsduckTuner() = default;

std::expected<void, TunerError> TsduckTuner::tune(const domain::Multiplex& multiplex)
{
    actual_.reset();
    discoveries_.clear();
    const auto locked = session_->tune(multiplex);
    if (locked) {
        CarrierWireWriter writer;
        actual_ = carrier_from_wire(multiplex.accept(writer));
    }
    return locked;
}

std::expected<std::vector<application::ScannedService>, TunerError> TsduckTuner::read_services()
{
    if (!actual_) { return std::unexpected(TunerError::failed); }
    discoveries_.clear();
    session_->clear_failure();
    const auto scanned = session_->scan_tables();
    if (!scanned) { return std::unexpected(scanned.error()); }
    const auto& scanner = **scanned;
    CarrierWireWriter writer;
    auto wire = actual_->accept(writer);
    ts::ModulationArgs observed;
    scanner.getTunerParameters(observed);
    if (wire.delivery == QVN_TD_TERRESTRIAL && wire.plp == -1) {
        if (observed.delivery_system == ts::DS_DVB_T2) { wire.second_generation = 1; }
        else if (observed.delivery_system == ts::DS_DVB_T) { wire.second_generation = 0; }
    }
    auto announced = NitCarrierReader().read(session_->duck(), scanner, *actual_);
    discoveries_ = std::move(announced.carriers);
    if (wire.delivery == QVN_TD_TERRESTRIAL && announced.current_t2) { wire.second_generation = 1; }
    actual_ = carrier_from_wire(wire);
    const auto selected = wire.plp == -1 ? std::nullopt : std::optional(domain::Plp::from(wire.plp).value());
    if (const auto verified = verify_pipe(selected, announced, session_->requires_pipe_confirmation()); !verified) {
        return std::unexpected(verified.error());
    }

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
