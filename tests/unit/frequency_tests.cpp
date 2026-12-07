#include <cstdint>
#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "refusal.hpp"
#include <catch2/generators/catch_generators.hpp>

#include "domain/frequency.hpp"

using qvn::domain::Frequency;
using qvn::domain::ValueError;

TEST_CASE("A frequency is made at each edge of the broadcast bands", "[domain][frequency]")
{
    const auto hertz = GENERATE(std::uint64_t{42'000'000}, std::uint64_t{546'000'000}, std::uint64_t{12'750'000'000});

    const auto made = Frequency::from_hertz(hertz);

    REQUIRE(made.has_value());
    CHECK(made->hertz() == hertz);
}

TEST_CASE("A frequency just outside the bands is refused by the side it left", "[domain][frequency]")
{
    CHECK(refusal_of(Frequency::from_hertz(41'999'999)) == ValueError::below_range);
    CHECK(refusal_of(Frequency::from_hertz(0)) == ValueError::below_range);
    CHECK(refusal_of(Frequency::from_hertz(12'750'000'001)) == ValueError::above_range);
    CHECK(refusal_of(Frequency::from_hertz(std::numeric_limits<std::uint64_t>::max())) == ValueError::above_range);
}

TEST_CASE("A megahertz typed as hertz is refused, never read as a frequency", "[domain][frequency]")
{
    CHECK_FALSE(Frequency::from_hertz(546).has_value());
}

TEST_CASE("Frequencies order by their hertz", "[domain][frequency]")
{
    const auto lower = Frequency::from_hertz(498'000'000).value();
    const auto higher = Frequency::from_hertz(546'000'000).value();

    CHECK(lower < higher);
    CHECK(lower == Frequency::from_hertz(498'000'000).value());
}