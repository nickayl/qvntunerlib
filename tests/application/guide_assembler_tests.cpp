#include <chrono>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "application/guide_assembler.hpp"

using namespace qvn::application;
using namespace std::chrono_literals;
using Catch::Matchers::ContainsSubstring;
using qvn::domain::ServiceId;

namespace {

std::chrono::sys_seconds at(int year, unsigned month, unsigned day, int hour, int minute)
{
    return std::chrono::sys_days(std::chrono::year(year) / month / day) + std::chrono::hours(hour) + std::chrono::minutes(minute);
}

GuideEvent event(std::uint16_t service, std::uint16_t id, std::chrono::sys_seconds starts, std::chrono::seconds lasts, std::string title,
    std::string description = "")
{
    return GuideEvent{8572, 203, ServiceId(service), id, starts, lasts, std::move(title), std::move(description)};
}

std::size_t count(const std::string& text, std::string_view piece)
{
    std::size_t found = 0;
    for (auto at = text.find(piece); at != std::string::npos; at = text.find(piece, at + piece.size())) {
        ++found;
    }
    return found;
}

} // namespace

TEST_CASE("A guide names each channel once and orders its programmes by start", "[application][guide]")
{
    const std::vector events{event(1552, 2, at(2026, 12, 7, 15, 0), 30min, "Later"), event(1551, 1, at(2026, 12, 7, 14, 0), 60min, "First"),
        event(1552, 1, at(2026, 12, 7, 14, 0), 60min, "Earlier")};

    const auto guide = GuideAssembler().assemble(events).value();

    CHECK(count(guide, "<channel id=\"8572.203.1551\"/>") == 1);
    CHECK(count(guide, "<channel id=\"8572.203.1552\"/>") == 1);
    CHECK(guide.find("Earlier") < guide.find("Later"));
    CHECK_THAT(guide, ContainsSubstring("start=\"20261207140000 +0000\" stop=\"20261207150000 +0000\" channel=\"8572.203.1551\""));
}

TEST_CASE("Italian accents pass whole and markup in a title is escaped", "[application][guide]")
{
    const std::vector events{event(1551, 1, at(2026, 12, 7, 12, 55), 25min, "Caff\xC3\xA8 Italia <live> & \"pi\xC3\xB9\"", "Perch\xC3\xA9 s\xC3\xAC")};

    const auto guide = GuideAssembler().assemble(events).value();

    CHECK_THAT(guide, ContainsSubstring("<title>Caff\xC3\xA8 Italia &lt;live&gt; &amp; &quot;pi\xC3\xB9&quot;</title>"));
    CHECK_THAT(guide, ContainsSubstring("<desc>Perch\xC3\xA9 s\xC3\xAC</desc>"));
}

TEST_CASE("Bytes that are not UTF-8 become U+FFFD and never break the document", "[application][guide]")
{
    const std::string broken = std::string("Caff\xE8 ") + "\xC3" + " \xED\xA0\x80 \xC0\xAF \xF4\x90\x80\x80 end\xE2\x82";
    const std::vector events{event(1551, 1, at(2026, 12, 7, 12, 0), 10min, broken)};

    const auto guide = GuideAssembler().assemble(events).value();

    CHECK_THAT(guide, ContainsSubstring("<title>Caff\xEF\xBF\xBD "));
    CHECK_THAT(guide, ContainsSubstring(" end\xEF\xBF\xBD\xEF\xBF\xBD</title>"));
    CHECK(guide.find('\xE8') == std::string::npos);
    CHECK(guide.find("\xED\xA0\x80") == std::string::npos);
    CHECK_THAT(guide, ContainsSubstring("</tv>"));
}

TEST_CASE("Control characters are dropped, line breaks are kept", "[application][guide]")
{
    const std::vector events{event(1551, 1, at(2026, 12, 7, 12, 0), 10min, std::string("A\x01\x1F") + "B", std::string("one\ntwo\0three", 13))};

    const auto guide = GuideAssembler().assemble(events).value();

    CHECK_THAT(guide, ContainsSubstring("<title>AB</title>"));
    CHECK_THAT(guide, ContainsSubstring("<desc>one\ntwothree</desc>"));
}

TEST_CASE("An event announced again is written once, as last announced", "[application][guide]")
{
    const std::vector events{event(1551, 7, at(2026, 12, 7, 20, 0), 60min, "Old title"), event(1551, 7, at(2026, 12, 7, 20, 30), 90min, "New title")};

    const auto guide = GuideAssembler().assemble(events).value();

    CHECK(count(guide, "<programme ") == 1);
    CHECK_THAT(guide, ContainsSubstring("New title"));
    CHECK_THAT(guide, ContainsSubstring("start=\"20261207203000 +0000\" stop=\"20261207220000 +0000\""));
    CHECK(guide.find("Old title") == std::string::npos);
}

TEST_CASE("A programme across midnight and across a year keeps universal time", "[application][guide]")
{
    const std::vector events{event(1551, 1, at(2026, 12, 31, 23, 30), 60min, "Countdown")};

    const auto guide = GuideAssembler().assemble(events).value();

    CHECK_THAT(guide, ContainsSubstring("start=\"20261231233000 +0000\" stop=\"20270101003000 +0000\""));
}

TEST_CASE("An event of no length or of negative length is left out", "[application][guide]")
{
    const std::vector events{event(1551, 1, at(2026, 12, 7, 12, 0), 0s, "Nothing"), event(1551, 2, at(2026, 12, 7, 12, 0), -5min, "Backwards"),
        event(1551, 3, at(2026, 12, 7, 12, 0), 1s, "Shortest")};

    const auto guide = GuideAssembler().assemble(events).value();

    CHECK(count(guide, "<programme ") == 1);
    CHECK_THAT(guide, ContainsSubstring("Shortest"));
}

TEST_CASE("No event gives an empty, well-formed guide", "[application][guide]")
{
    const auto guide = GuideAssembler().assemble({}).value();

    CHECK(guide == "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<tv generator-info-name=\"qvntuner\">\n</tv>\n");
}

TEST_CASE("An overflowing event refuses either guide shape with a named reason", "[application][guide][boundary]")
{
    const std::vector events{
        event(1551, 1, std::chrono::sys_seconds::max() - 1s, 2s, "Overflow"),
        event(1551, 2, at(2026, 12, 7, 12, 0), 1s, "Valid"),
        event(1551, 3, at(2026, 12, 7, 12, 0), std::chrono::seconds::max(), "Maximum duration"),
    };
    const std::vector channels{GuideChannel{8572, 203, ServiceId(1551), 1, "One"}};
    for (const auto& guide : {GuideAssembler().assemble(events), GuideAssembler().assemble(events, channels)}) {
        REQUIRE_FALSE(guide);
        CHECK(guide.error() == GuideAssemblyError::time_overflow);
    }
}
