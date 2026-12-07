#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <spdlog/sinks/ostream_sink.h>

#include "application/multiplex_key.hpp"
#include "host/file_lineup_persistence.hpp"

#if defined(__linux__)
#include <unistd.h>
#endif

namespace {

using namespace qvn;
namespace fs = std::filesystem;

class SnapshotFixture final {
public:
    SnapshotFixture() : directory(fs::temp_directory_path() / ("qvn-lineup-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))),
        logger(std::make_shared<spdlog::logger>("fixture", std::make_shared<spdlog::sinks::ostream_sink_mt>(messages))), store(directory, logger)
    {
        if (!fs::create_directory(directory)) { throw std::runtime_error("cannot create snapshot fixture directory"); }
    }
    ~SnapshotFixture()
    {
        std::error_code ignored;
        fs::permissions(directory, fs::perms::owner_all, fs::perm_options::add, ignored);
        fs::remove_all(directory, ignored);
    }
    [[nodiscard]] fs::path file() const { return directory / "lineup.json"; }
    void write(std::string_view text) const { std::ofstream(file(), std::ios::binary) << text; }
    [[nodiscard]] std::string bytes() const
    {
        std::ifstream input(file(), std::ios::binary);
        return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    }
    fs::path directory;
    std::ostringstream messages;
    std::shared_ptr<spdlog::logger> logger;
    host::FileLineupPersistence store;
};

application::Channel channel(std::uint16_t service, std::uint32_t number, std::shared_ptr<const domain::Multiplex> carrier)
{
    return {{application::ScannedService{12, 34, domain::ServiceId(service), domain::Lcn::from(1).value(), "Canale \xC3\xA8 " + std::to_string(service)}, number}, std::move(carrier)};
}

std::shared_ptr<const domain::Multiplex> terrestrial()
{
    return std::make_shared<domain::TerrestrialMultiplex>(domain::Frequency::from_hertz(546'000'000).value(), 8'000'000, std::nullopt);
}

} // namespace

TEST_CASE("Lineup snapshots round-trip every delivery and preserve assigned numbers and duplicate LCNs", "[host][persistence]")
{
    SnapshotFixture fixture;
    const auto frequency = domain::Frequency::from_hertz(546'000'000).value();
    const auto satellite = domain::Frequency::from_hertz(11'700'000'000).value();
    const std::vector<application::Channel> channels{
        channel(1, 1, terrestrial()),
        channel(2, 1024, std::make_shared<domain::TerrestrialMultiplex>(frequency, 7'000'000, std::nullopt, domain::TerrestrialGeneration::second)),
        channel(3, 1025, std::make_shared<domain::TerrestrialMultiplex>(frequency, 8'000'000, domain::Plp::from(255).value())),
        channel(4, 1026, std::make_shared<domain::CableMultiplex>(frequency, 6'900'000)),
        channel(5, 1027, std::make_shared<domain::SatelliteMultiplex>(satellite, domain::Polarisation::vertical, 27'500'000, false)),
        channel(6, 1028, std::make_shared<domain::SatelliteMultiplex>(satellite, domain::Polarisation::right, 29'500'000, true)),
        channel(7, 1029, std::make_shared<domain::AtscMultiplex>(frequency)),
    };
    REQUIRE(fixture.store.save(channels).has_value());
    REQUIRE(fs::exists(fixture.file()));
    host::FileLineupPersistence reopened(fixture.directory, fixture.logger);
    const auto restored = reopened.load();
    REQUIRE(restored.size() == channels.size());
    application::MultiplexKeyReader reader;
    for (std::size_t at = 0; at < channels.size(); ++at) {
        INFO(at);
        CHECK(restored[at].numbered.number == channels[at].numbered.number);
        CHECK(restored[at].numbered.service.service == channels[at].numbered.service.service);
        CHECK(restored[at].numbered.service.original_network == 12);
        CHECK(restored[at].numbered.service.transport_stream == 34);
        CHECK(restored[at].numbered.service.lcn == domain::Lcn::from(1).value());
        CHECK(restored[at].numbered.service.name == channels[at].numbered.service.name);
        CHECK(reader.read(*restored[at].carrier) == reader.read(*channels[at].carrier));
    }
    CHECK(fixture.messages.str().empty());
}

TEST_CASE("A 5000-service scan survives restart without renumbering", "[host][persistence]")
{
    SnapshotFixture fixture;
    std::vector<application::Channel> channels;
    const auto carrier = terrestrial();
    for (std::uint16_t i = 1; i <= 5000; ++i) { channels.push_back(channel(i, static_cast<std::uint32_t>(i) + 1023, carrier)); }
    REQUIRE(fixture.store.save(channels).has_value());
    const auto loaded = fixture.store.load();
    REQUIRE(loaded.size() == 5000);
    CHECK(loaded.front().numbered.number == 1024);
    CHECK(loaded.back().numbered.number == 6023);
    CHECK(loaded.back().numbered.service.service.value() == 5000);
    CHECK(fixture.messages.str().empty());
}

TEST_CASE("A missing snapshot is empty; malformed and future versions are preserved aside", "[host][persistence]")
{
    SnapshotFixture fixture;
    CHECK(fixture.store.load().empty());
    CHECK(fixture.messages.str().empty());
    fixture.write(R"({"version":99,"channels":[]})");
    CHECK(fixture.store.load().empty());
    CHECK_FALSE(fs::exists(fixture.file()));
    CHECK(fs::exists(fixture.directory / "lineup.json.rejected"));
    const auto warned = fixture.messages.str();
    REQUIRE_FALSE(warned.empty());
    CHECK_THAT(warned, Catch::Matchers::ContainsSubstring("malformed or unsupported"));
    fixture.write(R"({"version":1,"channels":[)");
    CHECK(fixture.store.load().empty());
    CHECK(fs::exists(fixture.directory / "lineup.json.rejected.1"));
    CHECK(fixture.messages.str() == warned);
}

TEST_CASE("An abandoned temporary snapshot and an empty scan leave the old complete file intact", "[host][persistence]")
{
    SnapshotFixture fixture;
    const std::vector channels{channel(1, 1, terrestrial())};
    REQUIRE(fixture.store.save(channels).has_value());
    const auto old = fixture.bytes();
    REQUIRE_FALSE(old.empty());
    std::ofstream(fixture.directory / "lineup.json.tmp.power-cut") << R"({"version":1,"channels":[)";
    REQUIRE(fixture.store.save({}).has_value());
    CHECK(fixture.bytes() == old);
    const auto loaded = fixture.store.load();
    REQUIRE(loaded.size() == 1);
    CHECK(loaded[0].numbered.service.service.value() == 1);
}

TEST_CASE("Duplicate assigned numbers, missing generation, oversized or nested data are refused as whole snapshots", "[host][persistence]")
{
    SnapshotFixture fixture;
    const std::string entry = R"({"number":1,"network":12,"transport":34,"service":1,"lcn":1,"name":"A","carrier":{"delivery":"terrestrial","frequency":546000000,"bandwidth":8000000,"generation":1,"plp":null}})";
    const std::string prefix = R"({"version":1,"channels":[)";
    fixture.write(prefix + entry + "," + entry + "]}");
    CHECK(fixture.store.load().empty());
    fixture.write(R"({"version":1,"channels":[{"number":1,"network":12,"transport":34,"service":1,"lcn":1,"name":"A","carrier":{"delivery":"terrestrial","frequency":546000000,"bandwidth":8000000,"plp":null}}]})");
    CHECK(fixture.store.load().empty());
    fixture.write(R"({"version":1,"version":1,"channels":[]})");
    CHECK(fixture.store.load().empty());
    fixture.write(std::string(32, '[') + std::string(32, ']'));
    CHECK(fixture.store.load().empty());
    fixture.write(std::string(16 * 1024 * 1024 + 1, ' '));
    CHECK(fixture.store.load().empty());
    CHECK(fs::exists(fixture.directory / "lineup.json.rejected.4"));
}

TEST_CASE("A filesystem refusal returns a named error for the caller without throwing", "[host][persistence]")
{
    SnapshotFixture fixture;
    const std::vector channels{channel(1, 1, terrestrial())};
    // A directory at the destination refuses atomic replacement on every platform.
    REQUIRE(fs::create_directory(fixture.file()));
    const auto refused = fixture.store.save(channels);
    REQUIRE_FALSE(refused.has_value());
    CHECK_THAT(refused.error(), Catch::Matchers::ContainsSubstring("snapshot"));
    CHECK_FALSE(fixture.store.save(channels).has_value());
    CHECK(fixture.messages.str().empty());
    CHECK(fs::is_directory(fixture.file()));
}

#if defined(__linux__)
TEST_CASE("A read-only data directory preserves the last valid snapshot and returns a refusal", "[host][persistence]")
{
    if (geteuid() == 0) { SKIP("Permission enforcement requires an ordinary user"); }
    SnapshotFixture fixture;
    const std::vector old{channel(1, 1, terrestrial())};
    const std::vector newer{channel(2, 2, terrestrial())};
    REQUIRE(fixture.store.save(old).has_value());
    const auto bytes = fixture.bytes();
    fs::permissions(fixture.directory, fs::perms::owner_read | fs::perms::owner_exec);
    CHECK_FALSE(fixture.store.save(newer).has_value());
    CHECK_FALSE(fixture.store.save(newer).has_value());
    CHECK(fixture.messages.str().empty());
    CHECK(fixture.bytes() == bytes);
    const auto restored = fixture.store.load();
    REQUIRE(restored.size() == 1);
    CHECK(restored.front().numbered.service.service.value() == 1);
}
#endif

TEST_CASE("Empty failed scans never replace restored channels or their origin", "[host][persistence]")
{
    application::Lineup lineup;
    CHECK(lineup.origin() == application::LineupOrigin::empty);
    lineup.replace_restored({channel(1, 1, terrestrial())});
    CHECK(lineup.origin() == application::LineupOrigin::restored);
    lineup.replace({});
    CHECK(lineup.origin() == application::LineupOrigin::restored);
    REQUIRE(lineup.channel(1).has_value());
    lineup.replace({channel(2, 2, terrestrial())});
    CHECK(lineup.origin() == application::LineupOrigin::scanned);
    CHECK_FALSE(lineup.channel(1).has_value());
    REQUIRE(lineup.channel(2).has_value());
    lineup.replace({});
    CHECK(lineup.origin() == application::LineupOrigin::scanned);
    CHECK(lineup.channel(2).has_value());
}

TEST_CASE("A legacy line-up and each accepted scan generation survive reopening", "[host][lineup][generation]")
{
    SnapshotFixture fixture;
    fixture.write(R"({"version":1,"channels":[{"number":1,"network":12,"transport":34,"service":1,"lcn":1,"name":"A","carrier":{"delivery":"terrestrial","frequency":546000000,"bandwidth":8000000,"generation":1,"plp":null}}]})");
    const auto previous = fixture.store.load();
    REQUIRE(previous.size() == 1);
    CHECK(fixture.store.generation() == 0);
    REQUIRE(fixture.store.begin_scan(previous) == 1);
    host::FileLineupPersistence reopened(fixture.directory, fixture.logger);
    auto restored = reopened.load();
    REQUIRE(restored.size() == 1);
    CHECK(reopened.generation() == 1);
    CHECK(restored.front().numbered.service.name == "A");
    REQUIRE(reopened.begin_scan(restored) == 2);
    REQUIRE(reopened.save({}));
    host::FileLineupPersistence after_abort(fixture.directory, fixture.logger);
    CHECK(after_abort.load().size() == 1);
    CHECK(after_abort.generation() == 2);
    REQUIRE(after_abort.begin_scan(after_abort.load()) == 3);
}

TEST_CASE("An empty first scan persists its generation and a failed write never advances it", "[host][lineup][generation]")
{
    SnapshotFixture fixture;
    REQUIRE(fixture.store.begin_scan({}) == 1);
    host::FileLineupPersistence reopened(fixture.directory, fixture.logger);
    CHECK(reopened.load().empty());
    CHECK(reopened.generation() == 1);
    fixture.write(R"({"version":2,"scanGeneration":18446744073709551615,"channels":[]})");
    const auto saturated = fixture.bytes();
    host::FileLineupPersistence exhausted(fixture.directory, fixture.logger);
    CHECK(exhausted.load().empty());
    const auto maximum = (std::numeric_limits<std::uint64_t>::max)();
    CHECK(exhausted.generation() == maximum);
    const auto overflow = exhausted.begin_scan({});
    REQUIRE_FALSE(overflow);
    CHECK(overflow.error() == qvn::application::ScanGenerationError::exhausted);
    CHECK(exhausted.generation() == maximum);
    CHECK(fixture.bytes() == saturated);
    CHECK(fs::remove(fixture.file()));
    REQUIRE(fs::create_directory(fixture.file()));
    const auto refused = reopened.begin_scan({});
    REQUIRE_FALSE(refused);
    CHECK(refused.error() == qvn::application::ScanGenerationError::storage_refused);
    CHECK(reopened.generation() == 1);

}

TEST_CASE("Concurrent generation reservations serialize through the same snapshot", "[host][lineup][generation]")
{
    SnapshotFixture fixture;
    auto one = std::async(std::launch::async, [&] { return fixture.store.begin_scan({}); });
    auto two = std::async(std::launch::async, [&] { return fixture.store.begin_scan({}); });
    const auto first = one.get();
    const auto second = two.get();
    REQUIRE(first);
    REQUIRE(second);
    CHECK((*first == 1 || *first == 2));
    CHECK((*second == 1 || *second == 2));
    CHECK(*first != *second);
    host::FileLineupPersistence reopened(fixture.directory, fixture.logger);
    CHECK(reopened.load().empty());
    CHECK(reopened.generation() == 2);
}

TEST_CASE("Version two snapshots refuse absent, fractional or out of range generations", "[host][lineup][generation]")
{
    SnapshotFixture fixture;
    for (const std::string_view invalid : {
        R"({"version":2,"channels":[]})",
        R"({"version":2,"scanGeneration":-1,"channels":[]})",
        R"({"version":2,"scanGeneration":1.5,"channels":[]})",
        R"({"version":2,"scanGeneration":18446744073709551616,"channels":[]})"}) {
        fixture.write(invalid);
        CHECK(fixture.store.load().empty());
        CHECK(fixture.store.generation() == 0);
        CHECK_FALSE(fs::exists(fixture.file()));
    }
}
