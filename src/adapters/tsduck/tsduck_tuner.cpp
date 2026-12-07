#include "adapters/tsduck/tsduck_tuner.hpp"

#include <array>
#include <string_view>
#include <utility>

#include "tsDuckContext.h"
#include "tsModulationArgs.h"
#include "tsPDS.h"
#include "tsReport.h"
#include "tsService.h"
#include "tsTSScanner.h"
#include "tsTuner.h"

#if defined(TS_WINDOWS)
#include "tsCOM.h"
#endif

namespace qvn::adapters {

namespace {

using application::TunerError;

// Keeps the last error TSDuck reported, which carries the only cause it gives.
class FailureReport final : public ts::Report {
public:
    FailureReport() : ts::Report(ts::Severity::Info) {}

    void clear() { last_.clear(); }
    [[nodiscard]] const std::string& last() const noexcept { return last_; }

    // An unlisted message is a failure this build does not name.
    [[nodiscard]] TunerError reason() const
    {
        struct Known {
            std::string_view fragment;
            TunerError error;
        };
        static constexpr std::array known{
            Known{"cannot start DirectShow graph", TunerError::busy},
            Known{"Device or resource busy", TunerError::busy},
            Known{"no input DVB signal", TunerError::no_signal},
            Known{"no such device", TunerError::gone},
            Known{"No such device", TunerError::gone},
            Known{"not found", TunerError::gone},
        };
        for (const Known& each : known) {
            if (last_.find(each.fragment) != std::string::npos) {
                return each.error;
            }
        }
        return TunerError::failed;
    }

protected:
    void writeLog(int severity, const ts::UString& message) override
    {
        if (severity <= ts::Severity::Error) {
            last_ = message.toUTF8();
        }
    }

private:
    std::string last_;
};

// Describes a multiplex in the terms TSDuck tunes by.
class Modulation final : private domain::MultiplexVisitor<ts::ModulationArgs> {
public:
    [[nodiscard]] ts::ModulationArgs of(const domain::Multiplex& multiplex) { return multiplex.accept(*this); }

private:
    ts::ModulationArgs visit(const domain::TerrestrialMultiplex& multiplex) override
    {
        ts::ModulationArgs args;
        args.delivery_system = multiplex.plp() ? ts::DS_DVB_T2 : ts::DS_DVB_T;
        args.frequency = multiplex.frequency().hertz();
        args.bandwidth = multiplex.bandwidth_hertz();
        if (multiplex.plp()) {
            args.plp = multiplex.plp()->value();
        }
        return args;
    }

    ts::ModulationArgs visit(const domain::CableMultiplex& multiplex) override
    {
        ts::ModulationArgs args;
        args.delivery_system = ts::DS_DVB_C;
        args.frequency = multiplex.frequency().hertz();
        args.symbol_rate = multiplex.symbol_rate();
        return args;
    }
};

} // namespace

class TsduckTuner::Session final {
public:
    Session(std::string device, std::chrono::milliseconds lock_wait)
        : device(std::move(device)), lock_wait(lock_wait), duck(&report), tuner(duck)
    {
        // European networks send channel numbers without naming their private specifier.
        duck.setDefaultPDS(ts::PDS_EACEM);
    }

    std::string device;
    std::chrono::milliseconds lock_wait;
    FailureReport report;
#if defined(TS_WINDOWS)
    // BDA is COM: initialized before the tuner, released after it.
    ts::COM com{report};
#endif
    ts::DuckContext duck;
    ts::Tuner tuner;
    bool started = false;
};

TsduckTuner::TsduckTuner(std::string device, std::chrono::milliseconds lock_wait)
    : session_(std::make_unique<Session>(std::move(device), lock_wait))
{
}

TsduckTuner::~TsduckTuner()
{
    if (session_->tuner.isOpen()) {
        session_->tuner.close(true);
    }
}

std::expected<void, TunerError> TsduckTuner::tune(const domain::Multiplex& multiplex)
{
    Session& session = *session_;
    session.report.clear();
    if (session.started) {
        session.tuner.stop(true);
        session.started = false;
    }
    if (!session.tuner.isOpen() && !session.tuner.open(ts::UString::FromUTF8(session.device), false)) {
        return std::unexpected(session.report.reason());
    }

    session.tuner.setSignalTimeout(session.lock_wait);
    session.tuner.setSignalTimeoutSilent(false);
    ts::ModulationArgs args = Modulation().of(multiplex);
    if (!session.tuner.tune(args) || !session.tuner.start()) {
        const TunerError reason = session.report.reason();
        // A graph that did not start is left closed, or the next start fails too.
        session.tuner.close(true);
        return std::unexpected(reason);
    }

    session.started = true;
    return {};
}

std::expected<std::vector<application::ScannedService>, TunerError> TsduckTuner::read_services()
{
    Session& session = *session_;
    session.report.clear();
    const ts::TSScanner scanner(session.duck, session.tuner, session.lock_wait);
    ts::ServiceList listed;
    if (!scanner.getServices(listed)) {
        return std::unexpected(session.report.last().empty() ? TunerError::no_signal : session.report.reason());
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
    return session_->report.last();
}

} // namespace qvn::adapters