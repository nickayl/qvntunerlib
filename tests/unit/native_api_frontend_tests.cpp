#include <memory>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "delivery/native_api_frontend.hpp"

using qvn::delivery::NativeApiFrontend;

namespace {

class FixedGuide final : public qvn::application::GuideSource {
public:
    std::string document() const override { return written; }

    std::string written = "<tv/>";
};

} // namespace

TEST_CASE("The native interface serves the guide as it stands at each request", "[delivery][api]")
{
    FixedGuide guide;
    NativeApiFrontend api(guide, std::make_shared<spdlog::logger>("test"));
    const auto port = api.start("127.0.0.1", 0);
    REQUIRE(port.has_value());
    httplib::Client client("127.0.0.1", *port);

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
    const FixedGuide guide;
    NativeApiFrontend api(guide, std::make_shared<spdlog::logger>("test"));
    const auto port = api.start("127.0.0.1", 0);
    REQUIRE(port.has_value());
    httplib::Client client("127.0.0.1", *port);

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