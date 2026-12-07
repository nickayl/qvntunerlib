#include "application/european_band_plan.hpp"

namespace qvn::application {

std::vector<CarrierAlternatives> EuropeanBandPlan::groups() const
{
    std::vector<CarrierAlternatives> groups;
    groups.reserve(36);
    const auto band = [&groups](std::uint64_t first, std::uint32_t width, unsigned channels) {
        for (unsigned channel = 0; channel < channels; ++channel) {
            const auto frequency = domain::Frequency::from_hertz(first + std::uint64_t(channel) * width).value();
            groups.emplace_back(
                std::make_shared<domain::TerrestrialMultiplex>(frequency, width, std::nullopt),
                std::vector<std::shared_ptr<const domain::Multiplex>>{
                    std::make_shared<domain::TerrestrialMultiplex>(frequency, width, std::nullopt, domain::TerrestrialGeneration::second)});
        }
    };
    band(177'500'000, 7'000'000, 8);
    band(474'000'000, 8'000'000, 28);
    return groups;
}

} // namespace qvn::application
