#include "application/european_band_plan.hpp"
#include "application/multiplex_key.hpp"
#include <catch2/catch_test_macros.hpp>
#include <set>

using namespace qvn;

TEST_CASE("The European plan groups two delivery alternatives at each of 36 frequencies", "[carrier][band]")
{
    const auto groups = application::EuropeanBandPlan().groups();
    REQUIRE(groups.size() == 36);
    std::set<application::MultiplexKey> seen;
    application::MultiplexKeyReader reader;
    for (std::size_t at = 0; at < groups.size(); ++at) {
        const auto candidates = groups[at].candidates();
        REQUIRE(candidates.size() == 2);
        const auto expected = at < 8 ? 177500000ULL + at * 7000000ULL : 474000000ULL + (at - 8) * 8000000ULL;
        for (std::size_t candidate = 0; candidate < candidates.size(); ++candidate) {
            const auto& mux = dynamic_cast<const domain::TerrestrialMultiplex&>(*candidates[candidate]);
            CHECK(mux.frequency().hertz() == expected);
            CHECK(mux.bandwidth_hertz() == (at < 8 ? 7000000u : 8000000u));
            CHECK(mux.generation() == (candidate == 0 ? domain::TerrestrialGeneration::first : domain::TerrestrialGeneration::second));
            CHECK_FALSE(mux.plp());
            CHECK(seen.insert(reader.read(mux)).second);
        }
    }
    CHECK(groups.back().candidates().front()->frequency().hertz() == 690000000);
    CHECK(application::EuropeanBandPlan().carriers().size() == 72);
    CHECK_THROWS_AS(application::CarrierAlternatives(nullptr), std::invalid_argument);
}
