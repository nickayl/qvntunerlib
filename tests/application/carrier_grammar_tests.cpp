#include "application/carrier_grammar.hpp"
#include "application/multiplex_key.hpp"

#include <algorithm>
#include <array>
#include <utility>
#include <vector>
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

TEST_CASE("Carrier errors name syntax, range and unregistered kinds without returning input", "[carrier]")
{
    const auto syntax = application::CarrierGrammar::parse("t:546000000:");
    const auto range = application::CarrierGrammar::parse("t:0");
    const auto missing = application::CarrierGrammar::parse("future:546000000");
    REQUIRE_FALSE(syntax);
    REQUIRE_FALSE(range);
    REQUIRE_FALSE(missing);
    CHECK(syntax.error() == application::CarrierError::syntax);
    CHECK(range.error() == application::CarrierError::range);
    CHECK(missing.error() == application::CarrierError::unknown_kind);
    CHECK(application::code_of(syntax.error()) == "carrier.syntax");
    CHECK(application::code_of(range.error()) == "carrier.range");
    CHECK(application::code_of(missing.error()) == "carrier.unknown_kind");
    const auto malformed_unknown = application::CarrierGrammar::parse("future:not-a-number");
    REQUIRE_FALSE(malformed_unknown);
    CHECK(malformed_unknown.error() == application::CarrierError::unknown_kind);
}

TEST_CASE("Satellite polarisation accepts all case variants without conflating them", "[carrier]")
{
    const std::array pairs{
        std::pair{"s:11700000000:h:27500000", "s:11700000000:H:27500000"},
        std::pair{"s:11700000000:v:27500000", "s:11700000000:V:27500000"},
        std::pair{"s:11700000000:l:27500000", "s:11700000000:L:27500000"},
        std::pair{"s:11700000000:r:27500000", "s:11700000000:R:27500000"},
    };
    application::MultiplexKeyReader identity;
    std::vector<application::MultiplexKey> keys;
    for (const auto& [lower, upper] : pairs) {
        const auto first = application::CarrierGrammar::parse(lower);
        const auto second = application::CarrierGrammar::parse(upper);
        REQUIRE(first);
        REQUIRE(second);
        const auto key = identity.read(*first->multiplex());
        CHECK(key == identity.read(*second->multiplex()));
        CHECK(std::ranges::find(keys, key) == keys.end());
        keys.push_back(key);
    }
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

namespace {
/// @brief Supplies a grammar spelling for each multiplex leaf.
class CarrierSpelling final : public domain::MultiplexVisitor<std::string_view> {
public:
    std::string_view visit(const domain::TerrestrialMultiplex&) override { return "t:546000000"; }
    std::string_view visit(const domain::CableMultiplex&) override { return "c:546000000:6900000"; }
    std::string_view visit(const domain::SatelliteMultiplex&) override { return "s:11700000000:v:27500000:2"; }
    std::string_view visit(const domain::AtscMultiplex&) override { return "a:546000000"; }
};
}

TEST_CASE("Every multiplex leaf has a carrier spelling that recreates its identity", "[carrier][contract]")
{
    const auto terrestrial = domain::Frequency::from_hertz(546000000).value();
    const auto satellite = domain::Frequency::from_hertz(11700000000ULL).value();
    const std::array<std::shared_ptr<const domain::Multiplex>, 4> leaves{
        std::make_shared<domain::TerrestrialMultiplex>(terrestrial, 8000000, std::nullopt),
        std::make_shared<domain::CableMultiplex>(terrestrial, 6900000),
        std::make_shared<domain::SatelliteMultiplex>(satellite, domain::Polarisation::vertical, 27500000, true),
        std::make_shared<domain::AtscMultiplex>(terrestrial),
    };
    CarrierSpelling spelling;
    application::MultiplexKeyReader identity;
    for (const auto& leaf : leaves) {
        const auto parsed = application::CarrierGrammar::parse(leaf->accept(spelling));
        REQUIRE(parsed);
        CHECK(identity.read(*parsed->multiplex()) == identity.read(*leaf));
    }
}
