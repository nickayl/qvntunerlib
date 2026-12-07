#include <format>
#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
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
    qvn::application::LineupOrigin origin() const override { return listed.empty() ? qvn::application::LineupOrigin::empty : qvn::application::LineupOrigin::scanned; }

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

    void request_stop() noexcept override { ++stopped; }
    qvn::application::ScanStatus status() const override { return current; }

    int started = 0;
    std::atomic<int> stopped = 0;
    std::optional<qvn::application::ScanStartError> refusal;
    qvn::application::ScanStatus current;
};

class FixedDevices final : public qvn::application::DeviceInventory {
public:
    std::expected<std::vector<qvn::application::TunerDevice>, qvn::application::TunerError> list() const override { return present; }

    std::vector<qvn::application::TunerDevice> present;
};

constexpr const char* secret = "0123456789abcdef";

struct Served {
    explicit Served(std::string token = secret)
        : api(guide, lineup, scans, recordings, std::move(token), signal, devices, std::make_shared<spdlog::logger>("test"), std::chrono::milliseconds(5))
    {
        port = api.start("127.0.0.1", 0).value();
    }

    FixedGuide guide;
    FixedLineup lineup;
    FakeScans scans;
    qvn::application::SignalBoard signal{2};
    FixedDevices devices;
    qvn::application::DisabledRecordingLeases recordings;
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
    CHECK(health->body == std::format(R"({{"status":"ok","api":1,"lineup":"empty","version":"{}"}})", NativeApiFrontend::product_version));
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
    served.scans.current = {true, 1, 2, 38, qvn::application::ScanOutcome::completed};
    served.scans.current.band = {{*qvn::domain::Frequency::from_hertz(546000000), 38}, {*qvn::domain::Frequency::from_hertz(554000000), std::nullopt}};
    served.scans.current.preview = {"One"};
    served.scans.current.generation = 7;
    httplib::Client client("127.0.0.1", served.port);

    const auto asked = client.Post("/api/v1/scan", httplib::Headers{{"Authorization", "Bearer x"}}, "", "application/json");
    const auto status = client.Get("/api/v1/scan");

    REQUIRE(asked);
    CHECK(asked->status == 403);
    CHECK(asked->body == R"({"code":"scan.disabled"})");
    CHECK(served.scans.started == 0);
    REQUIRE(status);
    CHECK(status->body == R"({"running":true,"asked":1,"total":2,"services":38,"outcome":"completed","resumedFrom":null,"issues":[],"band":[{"frequency":546000000,"channels":38},{"frequency":554000000,"channels":null}],"preview":["One"],"generation":7})");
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
TEST_CASE("The signal names each tuner, closed or with what its driver states", "[delivery][api]")
{
    Served served;
    httplib::Client client("127.0.0.1", served.port);
    using qvn::application::SignalMeasure;
    using qvn::application::SignalUnit;

    const auto closed = client.Get("/api/v1/signal");
    served.signal.publish(1, {true, SignalMeasure{74, SignalUnit::percent}, SignalMeasure{-1500, SignalUnit::millidecibel}});
    served.signal.publish(0, {false, std::nullopt, SignalMeasure{9, SignalUnit::counter}});
    served.signal.publish(7, {true, std::nullopt, std::nullopt});
    const auto open = client.Get("/api/v1/signal");
    served.signal.clear(0);
    served.signal.clear(9);
    const auto cleared = client.Get("/api/v1/signal");

    REQUIRE(closed);
    CHECK(closed->body == R"([{"tuner":0,"open":false},{"tuner":1,"open":false}])");
    REQUIRE(open);
    CHECK(open->body
        == R"([{"tuner":0,"open":true,"locked":false,"strength":null,"noiseRatio":{"value":9,"unit":"counter"},"quality":null},)"
           R"({"tuner":1,"open":true,"locked":true,"strength":{"value":74,"unit":"percent"},"noiseRatio":{"value":-1500,"unit":"millidecibel"},"quality":null}])");
    REQUIRE(cleared);
    CHECK(cleared->body.starts_with(R"([{"tuner":0,"open":false},{"tuner":1,"open":true)"));
}

TEST_CASE("A client asking for events is sent readings until it leaves, and the frontend then stops", "[delivery][api]")
{
    Served served;
    std::string received;
    {
        httplib::Client client("127.0.0.1", served.port);
        const auto answer = client.Get("/api/v1/signal", httplib::Headers{{"Accept", "text/event-stream"}},
            [&](const char* data, std::size_t length) {
                received.append(data, length);
                if (received.find("\n\n") != std::string::npos) {
                    served.signal.publish(0, {true, std::nullopt, std::nullopt});
                }
                return received.find(R"("locked":true)") == std::string::npos;
            });
        CHECK_FALSE(answer);
    }

    CHECK(received.starts_with("data: [{\"tuner\":0,\"open\":false}"));
    CHECK(received.find(R"("locked":true)") != std::string::npos);
    served.api.stop();
}

TEST_CASE("Stopping the frontend ends a signal stream still being read", "[delivery][api]")
{
    Served served;
    std::atomic<int> events{0};
    std::jthread reader([&] {
        httplib::Client client("127.0.0.1", served.port);
        client.Get("/api/v1/signal", httplib::Headers{{"Accept", "text/event-stream"}}, [&](const char*, std::size_t) {
            ++events;
            return true;
        });
    });
    while (events == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    served.api.stop();
    reader.join();

    CHECK(events > 0);
}
TEST_CASE("The devices are listed with what they receive, as the machine has them at each request", "[delivery][api]")
{
    Served served;
    httplib::Client client("127.0.0.1", served.port);

    const auto none = client.Get("/api/v1/devices");
    served.devices.present = {{"Tuner \"A\"", "usb\\1", {"DVB-T", "DVB-T2"}}, {"B", "", {}}};
    const auto two = client.Get("/api/v1/devices");

    REQUIRE(none);
    CHECK(none->body == "[]");
    REQUIRE(two);
    CHECK(two->body == R"([{"name":"Tuner \"A\"","detail":"usb\\1","systems":["DVB-T","DVB-T2"],"vendorId":null,"productId":null},{"name":"B","detail":"","systems":[],"vendorId":null,"productId":null}])");
}
