#pragma once

#include "application/carrier_plan.hpp"

namespace qvn::application {

/// @brief Provides the current European terrestrial VHF III and UHF broadcast channels.
class EuropeanBandPlan final : public CarrierPlan {
public:
    /// @brief Gets VHF 5–12 at 7 MHz, then UHF 21–48 at 8 MHz, DVB-T before DVB-T2.
    [[nodiscard]] std::vector<CarrierAlternatives> groups() const override;
};

} // namespace qvn::application
