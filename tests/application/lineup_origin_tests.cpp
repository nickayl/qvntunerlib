#include <memory>

#include <catch2/catch_test_macros.hpp>

#include "application/lineup.hpp"

namespace {
using namespace qvn;

application::Channel channel(std::uint32_t number)
{
    const auto carrier = std::make_shared<domain::TerrestrialMultiplex>(domain::Frequency::from_hertz(546'000'000).value(), 8'000'000, std::nullopt);
    return {{application::ScannedService{12, 34, domain::ServiceId(static_cast<std::uint16_t>(number)), std::nullopt, "Fixture"}, number}, carrier};
}
} // namespace

TEST_CASE("An empty unsuccessful scan cannot erase a restored line-up", "[application][lineup]")
{
    application::Lineup lineup;
    CHECK(lineup.origin() == application::LineupOrigin::empty);
    lineup.replace_restored({channel(1)});
    CHECK(lineup.origin() == application::LineupOrigin::restored);
    lineup.replace({});
    CHECK(lineup.origin() == application::LineupOrigin::restored);
    REQUIRE(lineup.channel(1).has_value());
    lineup.replace({channel(2)});
    CHECK(lineup.origin() == application::LineupOrigin::scanned);
    CHECK_FALSE(lineup.channel(1).has_value());
    REQUIRE(lineup.channel(2).has_value());
    lineup.replace({});
    CHECK(lineup.origin() == application::LineupOrigin::empty);
}

TEST_CASE("A restored line-up retains its original duplicate filtering and refuses invalid carriers", "[application][lineup]")
{
    application::Lineup lineup;
    auto invalid = channel(3);
    invalid.carrier.reset();
    lineup.replace_restored({channel(1), channel(1), invalid});
    CHECK(lineup.origin() == application::LineupOrigin::restored);
    const auto services = lineup.services();
    REQUIRE(services.size() == 1);
    CHECK(services.front().number == 1);
    lineup.replace_restored({invalid});
    CHECK(lineup.origin() == application::LineupOrigin::empty);
    CHECK(lineup.services().empty());
}
