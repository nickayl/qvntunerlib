#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "refusal.hpp"

#include "domain/plp.hpp"
#include "domain/value_error.hpp"

using qvn::domain::Plp;
using qvn::domain::ValueError;

TEST_CASE("A pipe identifier is made at both edges of its range", "[domain][plp]")
{
    CHECK(Plp::from(0).value().value() == 0);
    CHECK(Plp::from(255).value().value() == 255);
}

TEST_CASE("A pipe identifier outside the range is refused, never wrapped", "[domain][plp]")
{
    CHECK(refusal_of(Plp::from(-1)) == ValueError::below_range);
    CHECK(refusal_of(Plp::from(256)) == ValueError::above_range);
    CHECK(refusal_of(Plp::from(std::numeric_limits<int>::min())) == ValueError::below_range);
    CHECK(refusal_of(Plp::from(std::numeric_limits<int>::max())) == ValueError::above_range);
}

TEST_CASE("Every refusal carries a stable code", "[domain][value]")
{
    CHECK(qvn::domain::code_of(ValueError::below_range) == "value.below_range");
    CHECK(qvn::domain::code_of(ValueError::above_range) == "value.above_range");
}