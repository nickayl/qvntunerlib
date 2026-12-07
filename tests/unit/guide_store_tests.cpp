#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "application/guide_store.hpp"
#include "application/lineup_guide.hpp"

using namespace qvn::application;
using namespace std::chrono_literals;
using Catch::Matchers::ContainsSubstring;
using qvn::domain::ServiceId;

namespace {

const std::chrono::sys_seconds noon = std::chrono::sys_days(std::chrono::year(2026) / 12 / 7) + 12h;

GuideEvent event(std::uint16_t service, std::uint16_t id, std::chrono::sys_seconds starts, std::chrono::seconds lasts, std::string title = "t")
{
    return GuideEvent{8572, 203, ServiceId(service), id, starts, lasts, std::move(title), {}};
}

class FixedLineup final : public LineupSource {
public:
    std::vector<NumberedService> services() const override { return listed; }

    std::vector<NumberedService> listed;
};

} // namespace

TEST_CASE("An event announced again replaces the one kept, even in a full store", "[application][guide][store]")
{
    GuideStore store(1);

    REQUIRE(store.put(event(1, 7, noon, 1h, "first"), noon));
    REQUIRE(store.put(event(1, 7, noon, 2h, "second"), noon));

    const auto kept = store.events();
    REQUIRE(kept.size() == 1);
    CHECK(kept[0].title == "second");
    CHECK(kept[0].lasts == 2h);
}

TEST_CASE("An event that ended, ends now or has no length is not kept", "[application][guide][store]")
{
    GuideStore store(8);

    CHECK_FALSE(store.put(event(1, 1, noon - 2h, 1h), noon));
    CHECK_FALSE(store.put(event(1, 2, noon - 1h, 1h), noon));
    CHECK_FALSE(store.put(event(1, 3, noon, 0s), noon));
    CHECK_FALSE(store.put(event(1, 4, noon + 1h, -1s), noon));
    CHECK(store.put(event(1, 5, noon - 1h, 1h + 1s), noon));
    CHECK(store.size() == 1);
}

TEST_CASE("A full store makes room from what ended and refuses when nothing has", "[application][guide][store]")
{
    GuideStore store(2);
    REQUIRE(store.put(event(1, 1, noon, 30min), noon));
    REQUIRE(store.put(event(1, 2, noon, 3h), noon));

    CHECK_FALSE(store.put(event(1, 3, noon + 1h, 1h), noon + 10min));
    CHECK(store.put(event(1, 3, noon + 1h, 1h), noon + 41min));
    CHECK(store.size() == 2);
    CHECK_FALSE(store.put(event(1, 4, noon + 2h, 1h), noon + 50min));
}

TEST_CASE("Writers on several threads lose no event", "[application][guide][store]")
{
    GuideStore store(4000);
    {
        std::vector<std::jthread> writers;
        for (std::uint16_t service = 0; service < 4; ++service) {
            writers.emplace_back([&store, service] {
                for (std::uint16_t id = 0; id < 1000; ++id) {
                    store.put(event(service, id, noon, 1h), noon);
                    static_cast<void>(store.size());
                }
            });
        }
    }

    CHECK(store.size() == 4000);
    CHECK(store.events().size() == 4000);
}

TEST_CASE("The guide of a line-up names its channels by number and leaves out a service it does not list", "[application][guide][store]")
{
    GuideStore store(8);
    REQUIRE(store.put(event(1551, 1, noon + 1h, 1h, "Dopo"), noon));
    REQUIRE(store.put(event(1551, 2, noon, 1h, "Prima & <ora>"), noon));
    REQUIRE(store.put(event(9999, 3, noon, 1h, "Altrove"), noon));
    FixedLineup lineup;
    lineup.listed = {NumberedService{ScannedService{8572, 203, ServiceId(1552), std::nullopt, "Rai 2"}, 2},
        NumberedService{ScannedService{8572, 203, ServiceId(1551), std::nullopt, "Rai <1>"}, 1},
        NumberedService{ScannedService{8572, 203, ServiceId(1551), std::nullopt, "Doppio"}, 501}};

    const std::string document = LineupGuide(lineup, store).document();

    CHECK_THAT(document, ContainsSubstring("<channel id=\"2\">\n    <display-name>Rai 2</display-name>"));
    CHECK_THAT(document, ContainsSubstring("<channel id=\"1\">\n    <display-name>Rai &lt;1&gt;</display-name>"));
    CHECK_THAT(document, !ContainsSubstring("Doppio") && !ContainsSubstring("Altrove") && !ContainsSubstring("id=\"501\""));
    const auto first = document.find("<title>Prima &amp; &lt;ora&gt;</title>");
    const auto second = document.find("<title>Dopo</title>");
    REQUIRE(first != std::string::npos);
    REQUIRE(second != std::string::npos);
    CHECK(first < second);
    CHECK_THAT(document, ContainsSubstring("<programme start=\"20261207120000 +0000\" stop=\"20261207130000 +0000\" channel=\"1\">"));
}

TEST_CASE("A line-up with no event still gives a well-formed guide with its channels", "[application][guide][store]")
{
    const GuideStore store(8);
    FixedLineup lineup;
    lineup.listed = {NumberedService{ScannedService{1, 1, ServiceId(1), std::nullopt, "Solo"}, 7}};

    CHECK(LineupGuide(lineup, store).document()
        == "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<tv generator-info-name=\"qvntuner\">\n  <channel id=\"7\">\n"
           "    <display-name>Solo</display-name>\n  </channel>\n</tv>\n");
}