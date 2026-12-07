#include <catch2/catch_test_macros.hpp>

#include "adapters/hdhomerun/hdhomerun_channel.hpp"

using namespace qvn;

TEST_CASE("An HDHomeRun carrier cannot silently discard a satellite polarisation or a PLP")
{
    adapters::HdHomeRunChannel channel;
    const auto frequency = *domain::Frequency::from_hertz(546'000'000);
    CHECK_FALSE(channel.encode(domain::TerrestrialMultiplex(frequency, 8'000'000, *domain::Plp::from(1))));
    CHECK_FALSE(channel.encode(domain::SatelliteMultiplex(frequency, domain::Polarisation::horizontal, 27'500'000, true)));
    CHECK_FALSE(channel.encode(domain::AtscMultiplex(*domain::Frequency::from_hertz(12'750'000'000))));
    CHECK_FALSE(channel.encode(domain::TerrestrialMultiplex(frequency, 7'500'000, std::nullopt)));
    REQUIRE(channel.encode(domain::TerrestrialMultiplex(frequency, 8'000'000, std::nullopt)) == "auto:546000000");
}

#include "adapters/hdhomerun/hdhomerun_backend.hpp"

TEST_CASE("An invalid HDHomeRun source is not treated as a discovered device")
{
    adapters::HdHomeRunBackend backend(application::BackendRequest{std::string(64, 'x')});
    CHECK(backend.inventory()->list().empty());
    auto tuner = backend.tuner(0);
    const auto carrier = domain::AtscMultiplex(*domain::Frequency::from_hertz(546'000'000));
    CHECK(tuner->tune(carrier).error() == application::TunerError::failed);
}

TEST_CASE("HDHomeRun encodes automatic terrestrial and cable carriers without truncating the frequency")
{
    adapters::HdHomeRunChannel channel;
    CHECK(channel.encode(domain::AtscMultiplex(*domain::Frequency::from_hertz(42'000'000))) == "auto:42000000");
    CHECK(channel.encode(domain::CableMultiplex(*domain::Frequency::from_hertz(1'002'000'000), 6'900'000)) == "auto:1002000000");
    CHECK_FALSE(channel.encode(domain::AtscMultiplex(*domain::Frequency::from_hertz(4'294'967'296ULL))));
}
