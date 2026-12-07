#include "../support/recording_telemetry.hpp"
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
    LineupOrigin origin() const override { return listed.empty() ? LineupOrigin::empty : LineupOrigin::scanned; }

    std::vector<NumberedService> listed;
};

} // namespace

TEST_CASE("An event announced again replaces the one kept, even in a full store", "[application][guide][store]")
{
    qvn::testing::RecordingTelemetry telemetry;
    GuideStore store(1, telemetry);

    REQUIRE(store.put(event(1, 7, noon, 1h, "first"), noon) == GuidePutResult::stored);
    REQUIRE(store.put(event(1, 7, noon, 2h, "second"), noon) == GuidePutResult::stored);

    const auto kept = store.events();
    REQUIRE(kept.size() == 1);
    CHECK(kept[0].title == "second");
    CHECK(kept[0].lasts == 2h);
}

TEST_CASE("An event that ended, ends now or has no length is not kept", "[application][guide][store]")
{
    qvn::testing::RecordingTelemetry telemetry;
    GuideStore store(8, telemetry);

    CHECK(store.put(event(1, 1, noon - 2h, 1h), noon) == GuidePutResult::expired);
    CHECK(store.put(event(1, 2, noon - 1h, 1h), noon) == GuidePutResult::expired);
    CHECK(store.put(event(1, 3, noon, 0s), noon) == GuidePutResult::invalid);
    CHECK(store.put(event(1, 4, noon + 1h, -1s), noon) == GuidePutResult::invalid);
    CHECK(store.put(event(1, 5, noon - 1h, 1h + 1s), noon) == GuidePutResult::stored);
    CHECK(store.size() == 1);
}

TEST_CASE("A full store makes room from what ended and refuses when nothing has", "[application][guide][store]")
{
    qvn::testing::RecordingTelemetry telemetry;
    GuideStore store(2, telemetry);
    REQUIRE(store.put(event(1, 1, noon, 30min), noon) == GuidePutResult::stored);
    REQUIRE(store.put(event(1, 2, noon, 3h), noon) == GuidePutResult::stored);

    CHECK(store.put(event(1, 3, noon + 1h, 1h), noon + 10min) == GuidePutResult::capacity_full);
    CHECK(store.put(event(1, 3, noon + 1h, 1h), noon + 41min) == GuidePutResult::stored);
    CHECK(store.size() == 2);
    CHECK(store.put(event(1, 4, noon + 2h, 1h), noon + 50min) == GuidePutResult::capacity_full);
}

TEST_CASE("Writers on several threads lose no event", "[application][guide][store]")
{
    qvn::testing::RecordingTelemetry telemetry;
    GuideStore store(4000, telemetry);
    {
        std::vector<std::jthread> writers;
        for (std::uint16_t service = 0; service < 4; ++service) {
            writers.emplace_back([&store, service] {
                for (std::uint16_t id = 0; id < 1000; ++id) {
                    static_cast<void>(store.put(event(service, id, noon, 1h), noon));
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
    qvn::testing::RecordingTelemetry telemetry;
    GuideStore store(8, telemetry);
    REQUIRE(store.put(event(1551, 1, noon + 1h, 1h, "Dopo"), noon) == GuidePutResult::stored);
    REQUIRE(store.put(event(1551, 2, noon, 1h, "Prima & <ora>"), noon) == GuidePutResult::stored);
    REQUIRE(store.put(event(9999, 3, noon, 1h, "Altrove"), noon) == GuidePutResult::stored);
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
    qvn::testing::RecordingTelemetry telemetry;
    const GuideStore store(8, telemetry);
    FixedLineup lineup;
    lineup.listed = {NumberedService{ScannedService{1, 1, ServiceId(1), std::nullopt, "Solo"}, 7}};

    CHECK(LineupGuide(lineup, store).document()
        == "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<tv generator-info-name=\"qvntuner\">\n  <channel id=\"7\">\n"
           "    <display-name>Solo</display-name>\n  </channel>\n</tv>\n");
}
TEST_CASE("A full guide store re-arms its sweep after the wall clock moved backwards", "[application][guide][store]")
{
    qvn::testing::RecordingTelemetry telemetry;
    GuideStore store(1, telemetry);
    REQUIRE(store.put(event(1, 1, noon, 3h), noon) == GuidePutResult::stored);
    REQUIRE(store.put(event(1, 2, noon + 3h, 1h), noon + 2h) == GuidePutResult::capacity_full);
    REQUIRE(store.put(event(1, 1, noon + 1h, 10min), noon + 1h) == GuidePutResult::stored);
    CHECK(store.put(event(1, 2, noon + 1h + 11min, 1h), noon + 1h + 11min) == GuidePutResult::stored);
    const auto kept = store.events();
    REQUIRE(kept.size() == 1);
    CHECK(kept[0].event == 2);
}

TEST_CASE("A clock jump backwards retains running events and a day forward clears expired ones", "[application][guide][store]")
{
    qvn::testing::RecordingTelemetry telemetry;
    GuideStore store(2, telemetry);
    REQUIRE(store.put(event(1, 1, noon, 3h), noon) == GuidePutResult::stored);
    REQUIRE(store.put(event(1, 2, noon, 4h), noon) == GuidePutResult::stored);
    CHECK(store.put(event(1, 3, noon + 5h, 1h), noon + 2h) == GuidePutResult::capacity_full);
    CHECK(store.put(event(1, 3, noon + 5h, 1h), noon + 1h) == GuidePutResult::capacity_full);
    CHECK(store.size() == 2);
    REQUIRE(store.put(event(1, 4, noon + 24h, 1h), noon + 24h) == GuidePutResult::stored);
    CHECK(store.size() == 1);
    CHECK(store.events().front().event == 4);
}

TEST_CASE("A guide store never admits more than its capacity under 100000 distinct events", "[application][guide][store]")
{
    qvn::testing::RecordingTelemetry telemetry;
    GuideStore store(5000, telemetry);
    std::size_t accepted = 0;
    for (std::uint32_t index = 0; index < 100'000; ++index) {
        accepted += store.put(event(static_cast<std::uint16_t>(index / 50'000), static_cast<std::uint16_t>(index % 50'000), noon, 1h), noon) == GuidePutResult::stored;
    }
    CHECK(accepted == 5000);
    CHECK(store.size() == 5000);
    CHECK(store.events().size() == 5000);
}

TEST_CASE("A guide store refuses durations beyond the DVB event range and overflowing end times", "[application][guide][store]")
{
    qvn::testing::RecordingTelemetry telemetry;
    GuideStore store(8, telemetry);
    CHECK(store.put(event(1, 1, noon, 99h + 59min + 59s), noon) == GuidePutResult::stored);
    CHECK(store.put(event(1, 2, noon, 100h), noon) == GuidePutResult::invalid);
    CHECK(store.put(event(1, 3, std::chrono::sys_seconds::max() - 1s, 2s), noon) == GuidePutResult::invalid);
    CHECK(store.size() == 1);
}

TEST_CASE("Programme times remain ordered in UTC across both European daylight-saving transitions", "[application][guide][store]")
{
    using namespace std::chrono;
    const sys_seconds spring = sys_days(year(2026) / 3 / 29) + 30min;
    const sys_seconds autumn = sys_days(year(2026) / 10 / 25) + 30min;
    const std::vector events{
        event(1, 4, autumn + 1h, 30min, "Autumn after"),
        event(1, 2, spring + 1h, 30min, "Spring after"),
        event(1, 3, autumn, 1h, "Autumn before"),
        event(1, 1, spring, 1h, "Spring before")
    };
    const auto guide = GuideAssembler().assemble(events).value();
    CHECK_THAT(guide, ContainsSubstring("start=\"20260329003000 +0000\" stop=\"20260329013000 +0000\""));
    CHECK_THAT(guide, ContainsSubstring("start=\"20261025003000 +0000\" stop=\"20261025013000 +0000\""));
    CHECK(guide.find("Spring before") < guide.find("Spring after"));
    CHECK(guide.find("Spring after") < guide.find("Autumn before"));
    CHECK(guide.find("Autumn before") < guide.find("Autumn after"));
}

TEST_CASE("A lineup guide safely renders an empty document when its event source overflows", "[application][guide][boundary]")
{
    /// @brief Supplies an event with an unrepresentable end.
    class OverflowEvents final : public GuideEventSource {
    public:
        std::vector<GuideEvent> events() const override
        {
            return {event(1551, 1, std::chrono::sys_seconds::max() - 1s, 2s, "Overflow")};
        }
    };
    FixedLineup lineup;
    const OverflowEvents source;
    const auto document = LineupGuide(lineup, source).document();
    CHECK(document == "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<tv generator-info-name=\"qvntuner\">\n</tv>\n");
}

TEST_CASE("Invalid and full guide events warn once each under concurrent arrivals; expiry stays silent", "[application][guide][store][outcomes]")
{
    class Reports final : public Telemetry {
    public:
        void report(TelemetryLevel level, std::string_view site, std::string_view) override
        {
            if (level != TelemetryLevel::warning) { ++wrong_level; }
            if (site == "guide.invalid") { ++invalid; }
            else if (site == "guide.capacity") { ++full; }
            else { ++unexpected; }
            if (store) { (void)store->size(); }
        }
        GuideStore* store = nullptr;
        std::atomic<unsigned> invalid{0}, full{0}, unexpected{0}, wrong_level{0};
    } reports;
    GuideStore store(0, reports);
    reports.store = &store;
    CHECK(store.put(event(1, 1, noon - 2h, 1h), noon) == GuidePutResult::expired);
    CHECK(reports.invalid == 0);
    CHECK(reports.full == 0);
    std::atomic<unsigned> wrong_outcomes{0};
    {
        std::vector<std::jthread> writers;
        for (unsigned index = 0; index < 8; ++index) {
            writers.emplace_back([&] {
                for (unsigned attempt = 0; attempt < 50; ++attempt) {
                    if (store.put(event(1, 1, noon, 0s), noon) != GuidePutResult::invalid) { ++wrong_outcomes; }
                    if (store.put(event(1, 2, noon, 1h), noon) != GuidePutResult::capacity_full) { ++wrong_outcomes; }
                }
            });
        }
    }
    CHECK(reports.invalid == 1);
    CHECK(reports.full == 1);
    CHECK(reports.wrong_level == 0);
    CHECK(reports.unexpected == 0);
    CHECK(wrong_outcomes == 0);
}
