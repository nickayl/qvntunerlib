#include "adapters/tsduck/tsduck_session.hpp"
#include "adapters/tsduck/tsduck_failure.hpp"
#include "adapters/tsduck/tsduck_platform.hpp"
#include "adapters/tsduck/tsduck_carrier_wire.hpp"
#include "adapters/tsduck/nit_carrier_reader.hpp"

#include <string_view>
#include <utility>

#include "tsDuckContext.h"
#include "tsModulationArgs.h"
#include "tsPDS.h"
#include "tsReport.h"
#include "tsTuner.h"
#include "tsTSScanner.h"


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
    [[nodiscard]] TunerError reason() const { return tuner_error_from_report(last_); }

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
        args.delivery_system = multiplex.generation() == domain::TerrestrialGeneration::second ? ts::DS_DVB_T2 : ts::DS_DVB_T;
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
    State(std::string named, std::chrono::milliseconds wait, const TsduckPlatform& native)
        : platform(native), device(std::move(named)), lock_wait(wait), thread(platform.enter_thread(report)), duck(&report), tuner(duck)
    {
        // European networks send channel numbers without naming their private specifier.
        duck.setDefaultPDS(ts::PDS_EACEM);
    }

    const TsduckPlatform& platform;
    std::string device;
    std::chrono::milliseconds lock_wait;
    FailureReport report;
    std::unique_ptr<TsduckThreadContext> thread;
    ts::DuckContext duck;
    ts::Tuner tuner;
    std::unique_ptr<application::VendorExtension> extension;
    bool started = false;
};

TsduckSession::TsduckSession(std::string device, std::chrono::milliseconds lock_wait, const TsduckPlatform& platform)
    : state_(std::make_unique<State>(std::move(device), lock_wait, platform))
{
}

bool TsduckSession::requires_pipe_confirmation() const noexcept
{
    return state_->platform.requires_pipe_confirmation();
}

TsduckSession::~TsduckSession()
{
    if (state_->tuner.isOpen()) {
        state_->tuner.close(true);
    }
}

std::expected<void, TunerError> TsduckSession::tune_carrier(const domain::Multiplex& multiplex)
{
    State& state = *state_;
    state.report.clear();
    if (state.started) {
        if (!state.tuner.stop(true)) {
            const auto refused = state.report.reason();
            state.tuner.close(true);
            state.started = false;
            return std::unexpected(refused);
        }
        state.started = false;
    }
    if (!state.tuner.isOpen() && !state.tuner.open(ts::UString::FromUTF8(state.device), false)) {
        return std::unexpected(state.report.reason());
    }

    state.extension = state.platform.signal_extension(state.tuner);
    state.tuner.setSignalTimeout(state.lock_wait);
    state.tuner.setSignalTimeoutSilent(false);
    ts::ModulationArgs args = Modulation().of(multiplex);
    if (!state.tuner.tune(args)) {
        const auto error = state.report.reason();
        state.tuner.close(true);
        return std::unexpected(error);
    }
    return {};
}

std::expected<void, TunerError> TsduckSession::tune(const domain::Multiplex& multiplex)
{
    if (const auto tuned = tune_carrier(multiplex); !tuned) { return tuned; }
    auto& state = *state_;
    if (!state.tuner.start()) {
        const auto reason = state.report.reason();
        state.tuner.close(true);
        return std::unexpected(reason);
    }
    state.started = true;
    return {};
}

std::expected<std::unique_ptr<ts::TSScanner>, TunerError> TsduckSession::scan(const domain::Multiplex& multiplex)
{
    if (const auto tuned = tune_carrier(multiplex); !tuned) { return std::unexpected(tuned.error()); }
    auto& state = *state_;
    if (!state.tuner.setReceiveTimeout(state.lock_wait)) {
        state.tuner.close(true);
        return std::unexpected(TunerError::failed);
    }
    auto scanner = std::make_unique<ts::TSScanner>(state.duck, state.tuner, state.lock_wait);
    std::shared_ptr<ts::PAT> pat;
    scanner->getPAT(pat);
    if (!pat) {
        const auto reason = state.report.last().empty() ? TunerError::no_signal : state.report.reason();
        state.tuner.close(true);
        return std::unexpected(reason);
    }
    return scanner;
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

std::expected<void, TunerError> TsduckSession::verify_reception(const domain::Multiplex& multiplex)
{
    CarrierWireWriter writer;
    const auto wire = multiplex.accept(writer);
    if (wire.delivery != QVN_TD_TERRESTRIAL || wire.plp == -1) { return {}; }
    const auto announced = NitCarrierReader().read_live(state_->duck, state_->tuner, multiplex, state_->lock_wait);
    return verify_pipe(domain::Plp::from(wire.plp).value(), announced, state_->platform.requires_pipe_confirmation());
}

std::optional<application::SignalReading> TsduckSession::read_signal()
{
    return state_->extension ? state_->extension->measure() : std::nullopt;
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
