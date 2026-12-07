#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "application/lineup_assembler.hpp"

using namespace qvn::application;
using qvn::domain::Frequency;
using qvn::domain::ServiceId;
using qvn::domain::TerrestrialMultiplex;

namespace {

std::shared_ptr<const qvn::domain::Multiplex> carrier(std::uint64_t hertz)
{
    return std::make_shared<TerrestrialMultiplex>(Frequency::from_hertz(hertz).value(), 8'000'000u, std::nullopt);
}

ReceivedService received(std::uint32_t number, std::uint64_t hertz)
{
    return ReceivedService{NumberedService{ScannedService{1, 1, ServiceId(static_cast<std::uint16_t>(number)), std::nullopt, "n"}, number},
        MultiplexKeyReader().read(TerrestrialMultiplex(Frequency::from_hertz(hertz).value(), 8'000'000u, std::nullopt))};
}

} // namespace

TEST_CASE("Each service is paired with the carrier it was read from, in the order of the report", "[application][lineup]")
{
    const std::vector carriers{carrier(498'000'000), carrier(546'000'000)};
    ScanReport report;
    report.services = {received(1, 546'000'000), received(2, 498'000'000), received(3, 546'000'000)};

    const auto channels = LineupAssembler().assemble(report, carriers);

    REQUIRE(channels.size() == 3);
    CHECK(channels[0].carrier == carriers[1]);
    CHECK(channels[1].carrier == carriers[0]);
    CHECK(channels[2].carrier == carriers[1]);
    CHECK(channels[1].numbered.number == 2);
}

TEST_CASE("A service whose multiplex is none of the carriers is left out, and a missing carrier is passed over", "[application][lineup]")
{
    const std::vector<std::shared_ptr<const qvn::domain::Multiplex>> carriers{nullptr, carrier(546'000'000)};
    ScanReport report;
    report.services = {received(1, 682'000'000), received(2, 546'000'000)};

    const auto channels = LineupAssembler().assemble(report, carriers);

    REQUIRE(channels.size() == 1);
    CHECK(channels[0].numbered.number == 2);
    CHECK(LineupAssembler().assemble(report, {}).empty());
}
