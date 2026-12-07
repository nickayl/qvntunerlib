#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "refusal.hpp"
#include <catch2/matchers/catch_matchers_string.hpp>
#include <spdlog/sinks/ostream_sink.h>

#include "delivery/hdhomerun_frontend.hpp"

using namespace qvn::delivery;
using Catch::Matchers::ContainsSubstring;
using qvn::application::NumberedService;
using qvn::application::ScannedService;
using qvn::domain::ServiceId;

namespace {

class FixedLineup final : public qvn::application::LineupSource {
public:
    std::vector<NumberedService> services() const override { return listed; }

    std::vector<NumberedService> listed;
};

struct Rig {
    Rig()
    {
        logger->set_level(spdlog::level::trace);
        lineup.listed.push_back(NumberedService{ScannedService{8572, 203, ServiceId(1551), std::nullopt, "Rai 1"}, 1});
    }

    std::ostringstream written;
    std::shared_ptr<spdlog::logger> logger =
        std::make_shared<spdlog::logger>("test", std::make_shared<spdlog::sinks::ostream_sink_mt>(written));
    FixedLineup lineup;
    HdHomeRunFrontend frontend{DeviceIdentity{"10AB12CD", "Quven tuner", "", 1}, lineup, logger};
};

} // namespace

TEST_CASE("A client reads the device and the line-up at the address it reached them by", "[delivery][frontend]")
{
    Rig rig;
    const auto port = rig.frontend.start("127.0.0.1", 0);
    REQUIRE(port.has_value());
    httplib::Client client("127.0.0.1", *port);
    const std::string base = "http://127.0.0.1:" + std::to_string(*port);

    const auto discover = client.Get("/discover.json");
    const auto lineup = client.Get("/lineup.json");
    const auto status = client.Get("/lineup_status.json");

    REQUIRE(discover);
    CHECK(discover->status == 200);
    CHECK_THAT(discover->body, ContainsSubstring("\"BaseURL\":\"" + base + "\""));
    CHECK_THAT(discover->body, ContainsSubstring("\"TunerCount\":1"));
    REQUIRE(lineup);
    CHECK(lineup->body == "[{\"GuideNumber\":\"1\",\"GuideName\":\"Rai 1\",\"URL\":\"" + base + "/auto/v1\"}]");
    REQUIRE(status);
    CHECK_THAT(status->body, ContainsSubstring("\"ScanInProgress\":0"));
}

TEST_CASE("The line-up served is the one of the moment of the request", "[delivery][frontend]")
{
    Rig rig;
    const auto port = rig.frontend.start("127.0.0.1", 0).value();
    httplib::Client client("127.0.0.1", port);
    rig.lineup.listed.clear();

    const auto lineup = client.Get("/lineup.json");

    REQUIRE(lineup);
    CHECK(lineup->body == "[]");
}

TEST_CASE("A host header that is no address is refused and never written into a document", "[delivery][frontend]")
{
    Rig rig;
    const auto port = rig.frontend.start("127.0.0.1", 0).value();
    httplib::Client client("127.0.0.1", port);

    const auto hostile = client.Get("/discover.json", httplib::Headers{{"Host", "evil.test/\"},{\"x\":\""}});
    const auto oversized = client.Get("/lineup.json", httplib::Headers{{"Host", std::string(300, 'a')}});

    REQUIRE(hostile);
    CHECK(hostile->status == 400);
    CHECK(hostile->body.find("evil") == std::string::npos);
    REQUIRE(oversized);
    CHECK(oversized->status == 400);
    CHECK_THAT(rig.written.str(), ContainsSubstring("[warning]"));
}

TEST_CASE("An unknown path and a write to a document are refused", "[delivery][frontend]")
{
    Rig rig;
    const auto port = rig.frontend.start("127.0.0.1", 0).value();
    httplib::Client client("127.0.0.1", port);

    const auto unknown = client.Get("/lineup.xml");
    const auto written = client.Post("/lineup.json", std::string(100'000, 'x'), "application/json");

    REQUIRE(unknown);
    CHECK(unknown->status == 404);
    REQUIRE(written);
    CHECK(written->status >= 400);
}

TEST_CASE("A second start is refused, a busy port is named, and stop is safe twice", "[delivery][frontend]")
{
    Rig first;
    Rig second;
    const auto port = first.frontend.start("127.0.0.1", 0).value();

    const auto again = first.frontend.start("127.0.0.1", 0);
    const auto taken = second.frontend.start("127.0.0.1", port);

    REQUIRE_FALSE(again.has_value());
    CHECK(refusal_of(again) == FrontendError::already_started);
    REQUIRE_FALSE(taken.has_value());
    CHECK(refusal_of(taken) == FrontendError::bind_failed);
    CHECK(code_of(FrontendError::bind_failed) == "frontend.bind_failed");
    CHECK_THAT(second.written.str(), ContainsSubstring("[error]"));

    first.frontend.stop();
    first.frontend.stop();
    CHECK_THAT(first.written.str(), ContainsSubstring("[info]"));
    CHECK_FALSE(httplib::Client("127.0.0.1", port).Get("/discover.json"));
}

TEST_CASE("Each request is logged at debug with its status", "[delivery][frontend]")
{
    Rig rig;
    const auto port = rig.frontend.start("127.0.0.1", 0).value();

    httplib::Client("127.0.0.1", port).Get("/discover.json");
    rig.frontend.stop();

    CHECK_THAT(rig.written.str(), ContainsSubstring("[debug] HDHomeRun GET /discover.json -> 200"));
}