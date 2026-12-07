#include "adapters/tsduck/tsduck_platform.hpp"

#include "tsSignalState.h"
#include "tsTuner.h"

namespace qvn::adapters {
namespace {

std::optional<application::SignalMeasure> strength_of(const std::optional<ts::SignalState::Value>& value)
{
    if (!value) { return std::nullopt; }
    switch (value->unit) {
    case ts::SignalState::Unit::PERCENT: return application::SignalMeasure{value->value, application::SignalUnit::percent};
    case ts::SignalState::Unit::MDB: return application::SignalMeasure{value->value, application::SignalUnit::millidecibel};
    case ts::SignalState::Unit::COUNTER: return application::SignalMeasure{value->value, application::SignalUnit::counter};
    }
    return std::nullopt;
}

class DvbSignalExtension final : public application::VendorExtension {
public:
    explicit DvbSignalExtension(ts::Tuner& tuner) : tuner_(tuner) {}

    std::optional<application::SignalReading> measure() override
    {
        ts::SignalState state;
        if (!tuner_.getSignalState(state)) { return std::nullopt; }
        std::optional<application::SignalMeasure> ratio;
        if (state.signal_noise_ratio && state.signal_noise_ratio->unit == ts::SignalState::Unit::MDB) {
            ratio = application::SignalMeasure{state.signal_noise_ratio->value, application::SignalUnit::millidecibel};
        }
        return application::SignalReading{state.signal_locked, strength_of(state.signal_strength), ratio};
    }

    bool select(domain::Plp) override { return false; }

private:
    ts::Tuner& tuner_;
};

class GenericPlatform final : public TsduckPlatform {
public:
    std::optional<TsduckDeviceIdentity> identify(std::string_view) const override { return std::nullopt; }
    std::unique_ptr<TsduckThreadContext> enter_thread(ts::Report&) const override { return nullptr; }
    bool requires_pipe_confirmation() const noexcept override { return false; }
    bool supports_quality() const noexcept override { return false; }
    std::unique_ptr<application::VendorExtension> signal_extension(ts::Tuner& tuner) const override
    {
        return std::make_unique<DvbSignalExtension>(tuner);
    }
};

} // namespace

const TsduckPlatform& TsduckPlatform::instance()
{
    static const GenericPlatform platform;
    return platform;
}

} // namespace qvn::adapters
