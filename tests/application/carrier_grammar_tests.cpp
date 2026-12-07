#include "application/carrier_grammar.hpp"
#include "application/multiplex_key.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>

using namespace qvn;

TEST_CASE("Carrier grammar keeps the complete delivery parameters and legacy spelling", "[carrier]")
{
    const auto legacy = application::CarrierGrammar::parse("546000000");
    REQUIRE(legacy);
    const auto& terrestrial = dynamic_cast<const domain::TerrestrialMultiplex&>(*legacy->multiplex());
    CHECK(terrestrial.frequency().hertz() == 546000000);
    CHECK(terrestrial.bandwidth_hertz() == 8000000);
    CHECK_FALSE(terrestrial.plp());
    CHECK(terrestrial.generation() == domain::TerrestrialGeneration::first);
    const auto auto_t2 = application::CarrierGrammar::parse("t2:546000000");
    REQUIRE(auto_t2);
    const auto& selected_automatically = dynamic_cast<const domain::TerrestrialMultiplex&>(*auto_t2->multiplex());
    CHECK(selected_automatically.generation() == domain::TerrestrialGeneration::second);
    CHECK_FALSE(selected_automatically.plp());

    const auto named = application::CarrierGrammar::parse("t:177500000:7000000:255");
    REQUIRE(named);
    const auto& pipe = dynamic_cast<const domain::TerrestrialMultiplex&>(*named->multiplex());
    CHECK(pipe.bandwidth_hertz() == 7000000);
    REQUIRE(pipe.plp());
    CHECK(pipe.plp()->value() == 255);
    CHECK(pipe.generation() == domain::TerrestrialGeneration::second);

    const auto cable = application::CarrierGrammar::parse("c:450000000:6900000");
    REQUIRE(cable);
    CHECK(dynamic_cast<const domain::CableMultiplex&>(*cable->multiplex()).symbol_rate() == 6900000);

    const auto satellite = application::CarrierGrammar::parse("s:11700000000:v:27500000:2");
    REQUIRE(satellite);
    const auto& transpose = dynamic_cast<const domain::SatelliteMultiplex&>(*satellite->multiplex());
    CHECK(transpose.frequency().hertz() == 11700000000ULL);
    CHECK(transpose.polarisation() == domain::Polarisation::vertical);
    CHECK(transpose.symbol_rate() == 27500000);
    CHECK(transpose.second_generation());

    const auto atsc = application::CarrierGrammar::parse("a:573000000");
    REQUIRE(atsc);
    CHECK(dynamic_cast<const domain::AtscMultiplex&>(*atsc->multiplex()).frequency().hertz() == 573000000);
}

TEST_CASE("Carrier grammar refuses oversized, ambiguous and malformed fields", "[carrier]")
{
    constexpr std::array invalid{
        "", "t", "T:546000000", "t:0", "t:41999999", "a:12750000001", "t:-546000000",
        "t:+546000000", "t:546000000 ", "546000000junk", "t:546000000:", "t:546000000::0",
        "t:546000000:0", "t:546000000:4294967296", "t:546000000:8000000:256",
        "t:546000000:8000000:-1", "t:546000000:8000000:0:1", "c:450000000",
        "c:450000000:0", "c:450000000:4294967296", "c:450000000:6900000:0",
        "s:11700000000:z:27500000", "s:11700000000:h:27500000:3",
        "s:11700000000:h:0", "s:11700000000:h:27500000:2:1",
        "a:573000000:1", "18446744073709551616"
    };
    for (const auto* entry : invalid) {
        CAPTURE(entry);
        CHECK_FALSE(application::CarrierGrammar::parse(entry).has_value());
    }
    CHECK_FALSE(application::CarrierGrammar::parse(std::string(10000, '9')).has_value());
}

TEST_CASE("Explicit plans deduplicate equivalent spellings but keep different carriers and pipes", "[carrier]")
{
    const std::array<std::string, 7> entries{
        "546000000", "t:546000000", "t:546000000:8000000", "t:546000000:8000000:0",
        "c:546000000:6900000", "c:546000000:6900001", "a:546000000"
    };
    const auto plan = application::ExplicitCarrierPlan::parse(entries);
    REQUIRE(plan);
    REQUIRE(plan->carriers().size() == 5);
    REQUIRE(plan->groups().size() == 5);
    for (const auto& group : plan->groups()) { CHECK(group.candidates().size() == 1); }
    const std::array<std::string, 2> malformed{"546000000", "x:546000000"};
    CHECK_FALSE(application::ExplicitCarrierPlan::parse(malformed).has_value());
}
