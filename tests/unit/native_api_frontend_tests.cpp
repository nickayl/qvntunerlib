#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "delivery/native_api_frontend.hpp"

using qvn::delivery::NativeApiFrontend;

namespace {

class FixedGuide final : public qvn::application::GuideSource {
public:
    std::string document() const override { return written; }

    std::string written = "<tv/>";
};

class FixedLineup final : public qvn::application::LineupSource {
public:
    std::vector<qvn::application::NumberedService> services() const override { return listed; }

    std::vector<qvn::application::NumberedService> listed;
};

class FakeScans final : public qvn::application::ScanControl {
public:
    std::expected<void, qvn::application::ScanStartError> start() override
    {
        ++started;
        if (refusal) {
            return std::unexpected(*refusal);
        }
        return {};
    }

    qvn::application::ScanStatus status() const override { return current; }

    int started = 0;
    std::optional<qvn::application::ScanStartError> refusal;
    qvn::application::ScanStatus current;
};

constexpr const char* secret = "0123456789abcdef";

struct Served {
    explicit Served(std::string token = secret) : api(guide, lineup, scans, std::move(token), std::make_shared<spdlog::logger>("test"))
    {
        port = api.start("127.0.0.1", 0).value();
    }

    FixedGuide guide;
    FixedLineup lineup;
    FakeScans scans;
    NativeApiFrontend api;
    std::uint16_t port = 0;
};

} // namespace

TEST_CASE("The native interface serves the guide as it stands at each request", "[delivery][api]")
{
    Served served;
    FixedGuide& guide = served.guide;
    httplib::Client client("127.0.0.1", served.port);

    const auto first = client.Get("/api/v1/guide.xml");
    guide.written = "<tv>caff\xC3\xA8</tv>";
    const auto second = client.Get("/api/v1/guide.xml");

    REQUIRE(first);
    REQUIRE(second);
    CHECK(first->status == 200);
    CHECK(first->body == "<tv/>");
    CHECK(first->get_header_value("Content-Type") == "application/xml; charset=utf-8");
    CHECK(second->body == "<tv>caff\xC3\xA8</tv>");
}

TEST_CASE("The native interface answers its health and nothing outside its version", "[delivery][api]")
{
    Served served;
    httplib::Client client("127.0.0.1", served.port);

    const auto health = client.Get("/api/v1/health");
    REQUIRE(health);
    CHECK(health->body == R"({"status":"ok","api":1})");
    for (const char* path : {"/api/v2/guide.xml", "/guide.xml", "/api/v1/guide.xml/", "/api/v1/GUIDE.XML", "/discover.json"}) {
        const auto other = client.Get(path);
        REQUIRE(other);
        CHECK(other->status == 404);
    }
    const auto written = client.Post("/api/v1/guide.xml", "x", "text/plain");
    REQUIRE(written);
    CHECK(written->status == 404);
}
TEST_CASE("The line-up is listed with each channel's identity, and its names escaped", "[delivery][api]")
{
    Served served;
    served.lineup.listed = {{{8572, 203, qvn::domain::ServiceId(1551), std::nullopt, "Rai \"1\"\n"}, 1}};
    httplib::Client client("127.0.0.1", served.port);

    const auto listed = client.Get("/api/v1/lineup");
    served.lineup.listed.clear();
    const auto empty = client.Get("/api/v1/lineup");

    REQUIRE(listed);
    CHECK(listed->body == R"([{"number":1,"name":"Rai \"1\"\u000a","originalNetwork":8572,"transportStream":203,"service":1551}])");
    REQUIRE(empty);
    CHECK(empty->body == "[]");
}

TEST_CASE("A scan starts only for a request carrying the whole token", "[delivery][api]")
{
    Served served;
    httplib::Client client("127.0.0.1", served.port);
    const std::vector<std::string> wrong{"", secret, "Bearer", "Bearer 0123456789abcde", "Bearer 0123456789abcdeg",
        "Bearer 0123456789abcdef0", "bearer 0123456789abcdef", "Basic  0123456789abcdef"};

    for (const std::string& header : wrong) {
        const auto answer = client.Post("/api/v1/scan", httplib::Headers{{"Authorization", header}}, "", "application/json");
        INFO(header);
        REQUIRE(answer);
        CHECK(answer->status == 401);
        CHECK(answer->body == R"({"code":"token.invalid"})");
    }
    CHECK(served.scans.started == 0);

    const auto answer = client.Post("/api/v1/scan", httplib::Headers{{"Authorization", std::string("Bearer ") + secret}}, "", "application/json");
    REQUIRE(answer);
    CHECK(answer->status == 202);
    CHECK(served.scans.started == 1);
}

TEST_CASE("Without a token configured no request starts a scan, though its status is read", "[delivery][api]")
{
    Served served("");
    served.scans.current = {true, 3, 40, 38, qvn::application::ScanOutcome::completed};
    httplib::Client client("127.0.0.1", served.port);

    const auto asked = client.Post("/api/v1/scan", httplib::Headers{{"Authorization", "Bearer x"}}, "", "application/json");
    const auto status = client.Get("/api/v1/scan");

    REQUIRE(asked);
    CHECK(asked->status == 403);
    CHECK(asked->body == R"({"code":"scan.disabled"})");
    CHECK(served.scans.started == 0);
    REQUIRE(status);
    CHECK(status->body == R"({"running":true,"asked":3,"total":40,"services":38,"outcome":"completed"})");
}

TEST_CASE("A scan the device cannot start is a conflict naming why", "[delivery][api]")
{
    Served served;
    served.scans.refusal = qvn::application::ScanStartError::tuner_busy;
    httplib::Client client("127.0.0.1", served.port);

    const auto answer = client.Post("/api/v1/scan", httplib::Headers{{"Authorization", std::string("Bearer ") + secret}}, "", "application/json");

    REQUIRE(answer);
    CHECK(answer->status == 409);
    CHECK(answer->body == R"({"code":"tuner.busy"})");
}