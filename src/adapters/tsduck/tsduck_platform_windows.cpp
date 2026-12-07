#include "adapters/tsduck/tsduck_platform.hpp"
#include "adapters/bda/bda_vendor_extensions.hpp"

#include "tsCOM.h"
#include "tsSignalState.h"
#include "tsTuner.h"

namespace qvn::adapters {
namespace {

template<typename State>
concept QualityState = requires(const State& state) { state.signal_quality; };

class ComThreadContext final : public TsduckThreadContext {
public:
    explicit ComThreadContext(ts::Report& report) : com_(report) {}
private:
    ts::COM com_;
};

class WindowsPlatform final : public TsduckPlatform {
public:
    explicit WindowsPlatform(BdaVendorExtensions& registry) : registry_(registry) {}

    std::optional<TsduckDeviceIdentity> identify(std::string_view path) const override
    {
        const auto id = registry_.identify(path);
        if (!id) { return std::nullopt; }
        return TsduckDeviceIdentity{id->vendor, id->product};
    }

    std::unique_ptr<TsduckThreadContext> enter_thread(ts::Report& report) const override
    {
        return std::make_unique<ComThreadContext>(report);
    }

    bool requires_pipe_confirmation() const noexcept override { return true; }
    bool supports_quality() const noexcept override { return QualityState<ts::SignalState>; }

    std::unique_ptr<application::VendorExtension> signal_extension(ts::Tuner& tuner) const override
    {
        return registry_.open(tuner.devicePath().toUTF8(), [this, &tuner]() -> std::optional<application::SignalReading> {
            ts::SignalState state;
            if (!tuner.getSignalState(state)) { return std::nullopt; }
            return application::SignalReading{state.signal_locked, std::nullopt, std::nullopt, quality_of(state)};
        });
    }

private:
    template<typename State>
    std::optional<application::SignalMeasure> quality_of(const State& state) const
    {
        if constexpr (QualityState<State>) {
            if (state.signal_quality && state.signal_quality->unit == ts::SignalState::Unit::PERCENT &&
                state.signal_quality->value >= 0 && state.signal_quality->value <= 100) {
                return application::SignalMeasure{state.signal_quality->value, application::SignalUnit::percent};
            }
        }
        return std::nullopt;
    }

    BdaVendorExtensions& registry_;
};

} // namespace

const TsduckPlatform& TsduckPlatform::instance()
{
    static const WindowsPlatform platform(BdaVendorExtensions::shared());
    return platform;
}

} // namespace qvn::adapters
