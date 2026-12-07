#include <algorithm>
#include <array>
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
TEST_CASE("Conflicting announcements of one identity choose the lowest full carrier in every permutation", "[application][numbering]")
{
    using namespace qvn::domain;
    const auto low = MultiplexKeyReader().read(TerrestrialMultiplex(*Frequency::from_hertz(498'000'000), 8'000'000, std::nullopt));
    const auto high = MultiplexKeyReader().read(TerrestrialMultiplex(*Frequency::from_hertz(682'000'000), 8'000'000, std::nullopt));
    const auto second = MultiplexKeyReader().read(TerrestrialMultiplex(*Frequency::from_hertz(498'000'000), 8'000'000, std::nullopt, TerrestrialGeneration::second));
    auto chosen = service(1, 10, 100, 3);
    chosen.carrier = low;
    chosen.name = "chosen";
    auto farther = service(1, 10, 100, 1);
    farther.carrier = high;
    farther.name = "farther";
    auto newer = service(1, 10, 100, 2);
    newer.carrier = second;
    newer.name = "newer";
    auto other = service(2, 10, 101, 3);
    other.carrier = low;
    const std::array candidates{chosen, farther, newer, other};
    std::array<std::size_t, 4> order{0, 1, 2, 3};
    do {
        std::vector<ScannedService> input;
        for (const auto index : order) {
            input.push_back(candidates[index]);
        }
        auto numbered = ChannelNumbering().number(input);
        REQUIRE(numbered.size() == 2);
        CHECK(numbered[0].number == 3);
        CHECK(numbered[0].service.name == "chosen");
        CHECK(numbered[0].service.carrier == low);
        CHECK(numbered[1].service.service == ServiceId(101));
        CHECK(numbered[1].number == 4);
    } while (std::next_permutation(order.begin(), order.end()));
}

TEST_CASE("Five hundred duplicate service identities retain one complete lowest-carrier announcement", "[application][numbering]")
{
    using namespace qvn::domain;
    const auto low = MultiplexKeyReader().read(TerrestrialMultiplex(*Frequency::from_hertz(498'000'000), 8'000'000, std::nullopt));
    const auto high = MultiplexKeyReader().read(TerrestrialMultiplex(*Frequency::from_hertz(682'000'000), 8'000'000, std::nullopt));
    std::vector<ScannedService> input;
    for (std::uint16_t index = 1; index <= 500; ++index) {
        auto first = service(1, 10, index, index % 10 + 1);
        first.carrier = low;
        first.name = "low-" + std::to_string(index);
        auto duplicate = service(1, 10, index, 500);
        duplicate.carrier = high;
        duplicate.name = "wrong";
        input.push_back(std::move(first));
        input.push_back(std::move(duplicate));
    }
    std::mt19937 generator(20261207);
    std::vector<std::pair<std::uint16_t,std::uint32_t>> baseline;
    for (int round = 0; round < 10; ++round) {
        std::ranges::shuffle(input, generator);
        const auto numbered = ChannelNumbering().number(input);
        REQUIRE(numbered.size() == 500);
        for (const auto& entry : numbered) {
            CHECK(entry.service.carrier == low);
            CHECK(entry.service.name == "low-" + std::to_string(entry.service.service.value()));
        }
        const auto numbers = numbers_of(numbered);
        if (round == 0) {
            baseline = numbers;
        } else {
            CHECK(numbers == baseline);
        }
    }
}

TEST_CASE("Equal-carrier duplicate announcements are resolved by LCN then name", "[application][numbering]")
{
    auto a = service(1, 10, 10, 2);
    a.name = "Zulu";
    auto b = service(1, 10, 10, 2);
    b.name = "Alpha";
    auto c = service(1, 10, 10, 3);
    c.name = "Aardvark";
    const std::vector input{a, b, c};
    const auto numbered = ChannelNumbering().number(input);
    REQUIRE(numbered.size() == 1);
    CHECK(numbered[0].number == 2);
    CHECK(numbered[0].service.name == "Alpha");
}
