#include <algorithm>
#include <random>
#include <set>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "application/channel_numbering.hpp"

using namespace qvn::application;
using qvn::domain::Lcn;
using qvn::domain::ServiceId;

namespace {

ScannedService service(std::uint16_t network, std::uint16_t stream, std::uint16_t id, int lcn = 0)
{
    return ScannedService{network, stream, ServiceId(id), lcn == 0 ? std::nullopt : std::optional(Lcn::from(lcn).value()), "service"};
}

std::vector<std::pair<std::uint16_t, std::uint32_t>> numbers_of(const std::vector<NumberedService>& numbered)
{
    std::vector<std::pair<std::uint16_t, std::uint32_t>> said;
    for (const NumberedService& given : numbered) {
        said.emplace_back(given.service.service.value(), given.number);
    }
    return said;
}

} // namespace

TEST_CASE("Services keep the numbers their network gave them", "[application][numbering]")
{
    const std::vector services{service(1, 10, 300, 3), service(1, 10, 100, 1), service(1, 11, 200, 2)};

    const auto numbered = ChannelNumbering().number(services);

    CHECK(numbers_of(numbered) == std::vector<std::pair<std::uint16_t, std::uint32_t>>{{100, 1}, {200, 2}, {300, 3}});
}

TEST_CASE("Two claimants of one number: the lowest identity keeps it, the other follows the highest", "[application][numbering]")
{
    const std::vector services{service(2, 20, 500, 7), service(1, 10, 400, 7), service(1, 10, 100, 9)};

    const auto numbered = ChannelNumbering().number(services);

    CHECK(numbers_of(numbered) == std::vector<std::pair<std::uint16_t, std::uint32_t>>{{400, 7}, {100, 9}, {500, 10}});
}

TEST_CASE("Services with no number come last, after the displaced ones", "[application][numbering]")
{
    const std::vector services{service(1, 10, 900), service(3, 30, 600, 5), service(1, 10, 700, 5), service(1, 10, 800)};

    const auto numbered = ChannelNumbering().number(services);

    CHECK(numbers_of(numbered) == std::vector<std::pair<std::uint16_t, std::uint32_t>>{{700, 5}, {600, 6}, {800, 7}, {900, 8}});
}

TEST_CASE("The numbering is the same whatever order the scan found the services in", "[application][numbering]")
{
    std::vector services{service(1, 10, 1, 1), service(1, 10, 2, 1), service(2, 20, 3, 1), service(2, 20, 4),
        service(1, 11, 5, 1023), service(3, 30, 6, 1023), service(1, 10, 7)};
    const auto expected = numbers_of(ChannelNumbering().number(services));
    std::mt19937 shuffle(20261207);

    for (int round = 0; round < 50; ++round) {
        std::ranges::shuffle(services, shuffle);
        CHECK(numbers_of(ChannelNumbering().number(services)) == expected);
    }
}

TEST_CASE("Every service gets exactly one number, past the ten bits when the top is contested", "[application][numbering]")
{
    const std::vector services{service(1, 10, 1, 1023), service(1, 10, 2, 1023), service(1, 10, 3)};

    const auto numbered = ChannelNumbering().number(services);

    std::set<std::uint32_t> distinct;
    for (const NumberedService& given : numbered) {
        distinct.insert(given.number);
    }
    CHECK(distinct == std::set<std::uint32_t>{1023, 1024, 1025});
}

TEST_CASE("No service numbers nothing", "[application][numbering]")
{
    CHECK(ChannelNumbering().number({}).empty());
}