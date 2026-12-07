#include "adapters/tsduck/tsduck_session.hpp"

#include <array>
#include <string_view>
#include <utility>

#include "tsDuckContext.h"
#include "tsModulationArgs.h"
#include "tsPDS.h"
#include "tsReport.h"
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

    ts::ModulationArgs visit(const domain::SatelliteMultiplex& multiplex) override
    {
        ts::ModulationArgs args;
        args.delivery_system = multiplex.second_generation() ? ts::DS_DVB_S2 : ts::DS_DVB_S;
        args.frequency = multiplex.frequency().hertz();
        args.symbol_rate = multiplex.symbol_rate();
        args.polarity = polarity_of(multiplex.polarisation());
        return args;
    }

    ts::ModulationArgs visit(const domain::AtscMultiplex& multiplex) override
    {
        ts::ModulationArgs args;
        args.delivery_system = ts::DS_ATSC;
        args.frequency = multiplex.frequency().hertz();
        args.modulation = ts::VSB_8;
        return args;
    }

    static ts::Polarization polarity_of(domain::Polarisation polarisation)
    {
        switch (polarisation) {
        case domain::Polarisation::horizontal:
            return ts::POL_HORIZONTAL;
        case domain::Polarisation::vertical:
            return ts::POL_VERTICAL;
        case domain::Polarisation::left:
            return ts::POL_LEFT;
        case domain::Polarisation::right:
            return ts::POL_RIGHT;
        }
        return ts::POL_AUTO;
    }
};

} // namespace

class TsduckSession::State final {
public:
    State(std::string device, std::chrono::milliseconds lock_wait)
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

TsduckSession::TsduckSession(std::string device, std::chrono::milliseconds lock_wait)
    : state_(std::make_unique<State>(std::move(device), lock_wait))
{
}

TsduckSession::~TsduckSession()
{
    if (state_->tuner.isOpen()) {
        state_->tuner.close(true);
    }
}

std::expected<void, TunerError> TsduckSession::tune(const domain::Multiplex& multiplex)
{
    State& state = *state_;
    state.report.clear();
    if (state.started) {
        state.tuner.stop(true);
        state.started = false;
    }
    if (!state.tuner.isOpen() && !state.tuner.open(ts::UString::FromUTF8(state.device), false)) {
        return std::unexpected(state.report.reason());
    }

    state.tuner.setSignalTimeout(state.lock_wait);
    state.tuner.setSignalTimeoutSilent(false);
    ts::ModulationArgs args = Modulation().of(multiplex);
    if (!state.tuner.tune(args) || !state.tuner.start()) {
        const TunerError reason = state.report.reason();
        // A graph that did not start is left closed, or the next start fails too.
        state.tuner.close(true);
        return std::unexpected(reason);
    }

    state.started = true;
    return {};
}

ts::Tuner& TsduckSession::tuner() noexcept
{
    return state_->tuner;
}

ts::DuckContext& TsduckSession::duck() noexcept
{
    return state_->duck;
}

std::chrono::milliseconds TsduckSession::lock_wait() const noexcept
{
    return state_->lock_wait;
}

void TsduckSession::clear_failure()
{
    state_->report.clear();
}

const std::string& TsduckSession::last_failure() const noexcept
{
    return state_->report.last();
}

TunerError TsduckSession::failure_reason() const
{
    return state_->report.reason();
}

} // namespace qvn::adapters