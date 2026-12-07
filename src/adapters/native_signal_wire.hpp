#pragma once

#include "adapters/native_bridge_wire.h"
#include "application/signal_board.hpp"

namespace qvn::adapters {

/// @brief Converts a signal reading between the fixed-width boundary and the application role.
class SignalWire final {
public:
    /// @brief Writes a reading, preserving every available unit.
    [[nodiscard]] qvn_native_signal write(const application::SignalReading& reading) const noexcept
    {
        return {reading.locked ? 1 : 0, write_measure(reading.strength), write_measure(reading.noise_ratio), write_measure(reading.quality)};
    }
    /// @brief Reads the measures; absent and unrecognised units are not reported.
    [[nodiscard]] application::SignalReading read(const qvn_native_signal& reading) const noexcept
    {
        return {reading.locked != 0, read_measure(reading.strength), read_measure(reading.ratio), read_measure(reading.quality)};
    }
private:
    [[nodiscard]] static qvn_native_measure write_measure(const std::optional<application::SignalMeasure>& measure) noexcept
    {
        if (!measure) { return {0, QVN_NATIVE_ABSENT}; }
        switch (measure->unit) {
        case application::SignalUnit::counter: return {measure->value, QVN_NATIVE_COUNTER};
        case application::SignalUnit::percent: return {measure->value, QVN_NATIVE_PERCENT};
        case application::SignalUnit::millidecibel: return {measure->value, QVN_NATIVE_MILLIDECIBEL};
        }
        return {0, QVN_NATIVE_ABSENT};
    }
    [[nodiscard]] static std::optional<application::SignalMeasure> read_measure(const qvn_native_measure& measure) noexcept
    {
        switch (static_cast<qvn_native_unit>(measure.unit)) {
        case QVN_NATIVE_COUNTER: return application::SignalMeasure{measure.value, application::SignalUnit::counter};
        case QVN_NATIVE_PERCENT: return application::SignalMeasure{measure.value, application::SignalUnit::percent};
        case QVN_NATIVE_MILLIDECIBEL: return application::SignalMeasure{measure.value, application::SignalUnit::millidecibel};
        case QVN_NATIVE_ABSENT: return std::nullopt;
        }
        return std::nullopt;
    }
};

} // namespace qvn::adapters
