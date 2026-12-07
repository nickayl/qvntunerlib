#pragma once

#include <memory>
#include <stdexcept>

#include "adapters/native_bridge_wire.h"
#include "domain/multiplex.hpp"

namespace qvn::adapters {

/// @brief Writes every multiplex leaf to the fixed-width carrier boundary.
class CarrierWireWriter final : public domain::MultiplexVisitor<qvn_native_carrier> {
public:
    qvn_native_carrier visit(const domain::TerrestrialMultiplex& mux) override
    {
        return {mux.frequency().hertz(), mux.bandwidth_hertz(), 0, QVN_NATIVE_TERRESTRIAL,
            mux.plp() ? static_cast<int32_t>(mux.plp()->value()) : -1, 0,
            mux.generation() == domain::TerrestrialGeneration::second ? 1 : 0};
    }

    qvn_native_carrier visit(const domain::CableMultiplex& mux) override
    {
        return {mux.frequency().hertz(), 0, mux.symbol_rate(), QVN_NATIVE_CABLE, -1, 0, 0};
    }

    qvn_native_carrier visit(const domain::SatelliteMultiplex& mux) override
    {
        int32_t polarisation{};
        switch (mux.polarisation()) {
        case domain::Polarisation::horizontal: polarisation = QVN_NATIVE_HORIZONTAL; break;
        case domain::Polarisation::vertical: polarisation = QVN_NATIVE_VERTICAL; break;
        case domain::Polarisation::left: polarisation = QVN_NATIVE_LEFT; break;
        case domain::Polarisation::right: polarisation = QVN_NATIVE_RIGHT; break;
        }
        return {mux.frequency().hertz(), 0, mux.symbol_rate(), QVN_NATIVE_SATELLITE, -1,
            polarisation, mux.second_generation() ? 1 : 0};
    }

    qvn_native_carrier visit(const domain::AtscMultiplex& mux) override
    {
        return {mux.frequency().hertz(), 0, 0, QVN_NATIVE_ATSC, -1, 0, 0};
    }
};

/// @brief Restores a carrier from fixed-width boundary fields.
/// @exception std::invalid_argument A field cannot describe its delivery system.
[[nodiscard]] inline std::shared_ptr<const domain::Multiplex> carrier_from_wire(const qvn_native_carrier& value)
{
    const auto frequency = domain::Frequency::from_hertz(value.hz);
    if (!frequency) { throw std::invalid_argument("frequency"); }
    switch (static_cast<qvn_native_delivery>(value.delivery)) {
    case QVN_NATIVE_TERRESTRIAL: {
        std::optional<domain::Plp> pipe;
        if (value.plp != -1) {
            const auto selected = domain::Plp::from(value.plp);
            if (!selected) { throw std::invalid_argument("pipe"); }
            pipe = *selected;
        }
        if (value.bandwidth == 0 || (value.second_generation != 0 && value.second_generation != 1)) {
            throw std::invalid_argument("terrestrial parameters");
        }
        return std::make_shared<domain::TerrestrialMultiplex>(*frequency, value.bandwidth, pipe,
            value.second_generation == 1 ? domain::TerrestrialGeneration::second : domain::TerrestrialGeneration::first);
    }
    case QVN_NATIVE_CABLE:
        if (value.symbol_rate == 0) { throw std::invalid_argument("symbol rate"); }
        return std::make_shared<domain::CableMultiplex>(*frequency, value.symbol_rate);
    case QVN_NATIVE_SATELLITE: {
        if (value.symbol_rate == 0 || (value.second_generation != 0 && value.second_generation != 1)) {
            throw std::invalid_argument("satellite parameters");
        }
        domain::Polarisation polarisation;
        switch (static_cast<qvn_native_polarisation>(value.polarisation)) {
        case QVN_NATIVE_HORIZONTAL: polarisation = domain::Polarisation::horizontal; break;
        case QVN_NATIVE_VERTICAL: polarisation = domain::Polarisation::vertical; break;
        case QVN_NATIVE_LEFT: polarisation = domain::Polarisation::left; break;
        case QVN_NATIVE_RIGHT: polarisation = domain::Polarisation::right; break;
        default: throw std::invalid_argument("polarisation");
        }
        return std::make_shared<domain::SatelliteMultiplex>(*frequency, polarisation, value.symbol_rate, value.second_generation == 1);
    }
    case QVN_NATIVE_ATSC: return std::make_shared<domain::AtscMultiplex>(*frequency);
    default: throw std::invalid_argument("delivery");
    }
}

} // namespace qvn::adapters
