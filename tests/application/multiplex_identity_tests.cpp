#include "application/multiplex_key.hpp"
#include "application/multiplex_sharing.hpp"
#include <catch2/catch_test_macros.hpp>
#include <chrono>

using namespace qvn;
using namespace std::chrono_literals;

TEST_CASE("Two generations on the same frequency never share one tuner", "[sharing][multiplex]")
{
    const auto frequency = domain::Frequency::from_hertz(546000000).value();
    const domain::TerrestrialMultiplex legacy(frequency, 8000000, std::nullopt);
    const domain::TerrestrialMultiplex second(frequency, 8000000, std::nullopt, domain::TerrestrialGeneration::second);
    application::MultiplexKeyReader reader;
    const auto first_key = reader.read(legacy);
    const auto second_key = reader.read(second);
    CHECK(first_key != second_key);
    application::MultiplexSharing sharing(2, 200ms);
    auto a = sharing.lease<application::ViewerClaim>(first_key);
    auto b = sharing.lease<application::ViewerClaim>(second_key);
    auto c = sharing.lease<application::ViewerClaim>(second_key);
    REQUIRE(a);
    REQUIRE(b);
    REQUIRE(c);
    CHECK(a->tuner() != b->tuner());
    CHECK(b->tuner() == c->tuner());
}

TEST_CASE("Multiplex identity covers all tune-defining parameters and delivery systems", "[sharing][multiplex]")
{
    const auto frequency = domain::Frequency::from_hertz(546000000).value();
    application::MultiplexKeyReader reader;
    CHECK(reader.read(domain::TerrestrialMultiplex(frequency, 8000000, std::nullopt))
        != reader.read(domain::TerrestrialMultiplex(frequency, 7000000, std::nullopt)));
    CHECK(reader.read(domain::CableMultiplex(frequency, 6900000))
        != reader.read(domain::CableMultiplex(frequency, 6900001)));
    CHECK(reader.read(domain::CableMultiplex(frequency, 6900000))
        != reader.read(domain::AtscMultiplex(frequency)));
    CHECK(reader.read(domain::TerrestrialMultiplex(frequency, 8000000, std::nullopt))
        != reader.read(domain::AtscMultiplex(frequency)));
    const auto sat = domain::Frequency::from_hertz(11700000000).value();
    CHECK(reader.read(domain::SatelliteMultiplex(sat, domain::Polarisation::vertical, 27500000, false))
        != reader.read(domain::SatelliteMultiplex(sat, domain::Polarisation::vertical, 27500000, true)));
    CHECK(reader.read(domain::SatelliteMultiplex(sat, domain::Polarisation::vertical, 27500000, true))
        != reader.read(domain::SatelliteMultiplex(sat, domain::Polarisation::horizontal, 27500000, true)));
}

TEST_CASE("Ordering of every complete multiplex identity agrees with equality", "[sharing][multiplex]")
{
    const auto f = domain::Frequency::from_hertz(546000000).value();
    const auto s = domain::Frequency::from_hertz(11700000000).value();
    application::MultiplexKeyReader reader;
    const std::vector keys{
        reader.read(domain::TerrestrialMultiplex(f, 8000000, std::nullopt)),
        reader.read(domain::TerrestrialMultiplex(f, 8000000, std::nullopt, domain::TerrestrialGeneration::second)),
        reader.read(domain::TerrestrialMultiplex(f, 8000000, domain::Plp::from(0).value())),
        reader.read(domain::TerrestrialMultiplex(f, 8000000, domain::Plp::from(1).value())),
        reader.read(domain::TerrestrialMultiplex(f, 7000000, std::nullopt)),
        reader.read(domain::CableMultiplex(f, 6900000)), reader.read(domain::CableMultiplex(f, 6900001)),
        reader.read(domain::AtscMultiplex(f)),
        reader.read(domain::SatelliteMultiplex(s, domain::Polarisation::horizontal, 27500000, false)),
        reader.read(domain::SatelliteMultiplex(s, domain::Polarisation::horizontal, 27500000, true)),
        reader.read(domain::SatelliteMultiplex(s, domain::Polarisation::vertical, 27500000, true))
    };
    for (const auto& left : keys) {
        for (const auto& right : keys) {
            CHECK(((left <=> right) == std::strong_ordering::equal) == (left == right));
        }
    }
}
