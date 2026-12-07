#include <algorithm>
#include <atomic>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <tuple>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>
#include <spdlog/sinks/ostream_sink.h>

#include "loopback_http_peer.hpp"
#include "delivery/hdhomerun_frontend.hpp"
#include "delivery/native_api_frontend.hpp"
#include "delivery/recording_lease_documents.hpp"
#include "delivery/system_recording_lease_ids.hpp"

using namespace qvn::application;
using namespace qvn::delivery;
using namespace std::chrono_literals;

namespace {

constexpr std::string_view fixed_id = "0123456789abcdef0123456789abcdef";
constexpr std::string_view token = "0123456789abcdef";

class Guide final : public GuideSource {
public:
    std::string document() const override { return "<tv/>"; }
};
class Lineup final : public LineupSource {
public:
    std::vector<NumberedService> services() const override { return {}; }
    LineupOrigin origin() const override { return LineupOrigin::empty; }
};
class Scans final : public ScanControl {
public:
    std::expected<void, ScanStartError> start() override { return {}; }
    void request_stop() noexcept override {}
    ScanStatus status() const override { return {}; }
};
class Devices final : public DeviceInventory {
public:
    std::expected<std::vector<TunerDevice>, qvn::application::TunerError> list() const override { return {}; }
};
class Packet final : public ChannelStream {
public:
    std::expected<std::vector<std::uint8_t>, StreamEnd> read(std::chrono::milliseconds) override
    {
        if (sent_) {
            return std::unexpected(StreamEnd::source_ended);
        }
        sent_ = true;
        return std::vector<std::uint8_t>(188, 0x47);
    }
private:
    bool sent_ = false;
};
class BurstPacket final : public ChannelStream {
public:
    explicit BurstPacket(std::atomic<unsigned>& active) : active_(active) { ++active_; }
    ~BurstPacket() override { --active_; }
    std::expected<std::vector<std::uint8_t>, StreamEnd> read(std::chrono::milliseconds) override
    {
        return std::vector<std::uint8_t>(188 * 256, 0x47);
    }
private:
    std::atomic<unsigned>& active_;
};
class Viewers final : public ChannelStreams {
public:
    std::expected<std::unique_ptr<ChannelStream>, ChannelOpenError> open(std::uint32_t) override
    {
        ++opened;
        if (burst) {
            return std::make_unique<BurstPacket>(active);
        }
        return std::make_unique<Packet>();
    }
    std::atomic<unsigned> opened{0};
    std::atomic<unsigned> active{0};
    std::atomic<bool> burst{false};
};
class Recordings final : public RecordingLeases {
public:
    bool available() const noexcept override { return true; }
    std::expected<RecordingLease, ChannelOpenError> take(std::uint32_t channel) override
    {
        if (channel != 1 && channel != 2) {
            return std::unexpected(ChannelOpenError::unknown_channel);
        }
        if (held) {
            return std::unexpected(ChannelOpenError::tuner_busy);
        }
        held = RecordingLease{std::string(fixed_id), channel, 0};
        return *held;
    }
    std::expected<void, ChannelOpenError> release(std::string_view id) override
    {
        if (!held || held->id != id) {
            return std::unexpected(ChannelOpenError::lease_unknown);
        }
        held.reset();
        return {};
    }
    std::vector<RecordingLease> list() override { return held ? std::vector<RecordingLease>{*held} : std::vector<RecordingLease>{}; }
    std::expected<std::unique_ptr<ChannelStream>, ChannelOpenError> open(std::uint32_t channel, std::string_view id) override
    {
        if (!held || held->id != id) {
            return std::unexpected(ChannelOpenError::lease_unknown);
        }
        if (held->channel != channel) {
            return std::unexpected(ChannelOpenError::lease_channel_mismatch);
        }
        ++opened;
        return std::make_unique<Packet>();
    }
    std::optional<RecordingLease> held;
    std::atomic<unsigned> opened{0};
};

struct Rig {
    explicit Rig(std::string secret)
        : api(guide, lineup, scans, recordings, std::move(secret), signal, devices, logger),
          hdhr(DeviceIdentity{"10AB12CD","Quven tuner","",1}, lineup, viewers, recordings, logger)
    {
        logger->set_level(spdlog::level::debug);
        api_port = api.start("127.0.0.1", 0).value();
        hdhr_port = hdhr.start("127.0.0.1", 0).value();
    }
    std::ostringstream output;
    std::shared_ptr<spdlog::logger> logger = std::make_shared<spdlog::logger>("recordings", std::make_shared<spdlog::sinks::ostream_sink_mt>(output));
    Guide guide;
    Lineup lineup;
    Scans scans;
    SignalBoard signal{1};
    Devices devices;
    Viewers viewers;
    Recordings recordings;
    NativeApiFrontend api;
    HdHomeRunFrontend hdhr;
    std::uint16_t api_port{};
    std::uint16_t hdhr_port{};
};

nlohmann::json contract()
{
    std::ifstream file(QVN_CONTRACT_DIR "/recordingLeaseCases.json");
    return nlohmann::json::parse(file);
}

void check_case(Rig& rig, const nlohmann::json& test)
{
    const auto port = test.value("endpoint", "native") == "hdhomerun" ? rig.hdhr_port : rig.api_port;
    const auto path = test["path"].get<std::string>();
    const auto method = test["method"].get<std::string>();
    const auto status = test["status"].get<int>();
    const auto body = test["body"].get<std::string>();
    httplib::Headers headers;
    if (test.value("authorized", false)) {
        headers.emplace("Authorization", "Bearer " + std::string(token));
    }
    httplib::Client client("127.0.0.1", port);
    if (method == "POST") {
        const auto answer = client.Post(path, headers, test.value("requestBody", ""), "application/json");
        REQUIRE(answer);
        CHECK(answer->status == status);
        CHECK(answer->body == body);
    } else if (method == "DELETE") {
        const auto answer = client.Delete(path, headers);
        REQUIRE(answer);
        CHECK(answer->status == status);
        CHECK(answer->body == body);
    } else {
        const auto answer = client.Get(path, headers);
        REQUIRE(answer);
        CHECK(answer->status == status);
        CHECK(answer->body == body);
    }
}

} // namespace

TEST_CASE("Recording lease HTTP documents follow the shared contract and never log a lease id")
{
    Rig rig{std::string(token)};
    const auto cases = contract();
    for (const auto& test : cases["cases"]) {
        INFO(test["name"].get<std::string>());
        check_case(rig, test);
    }
    rig.api.stop();
    rig.hdhr.stop();
    CHECK(rig.output.str().find(fixed_id) == std::string::npos);
    CHECK(rig.recordings.held == std::nullopt);
    CHECK(rig.viewers.opened == 0);
}

TEST_CASE("Recording lease routes are disabled without a configured token")
{
    Rig rig{""};
    const auto cases = contract();
    for (const auto& test : cases["disabled"]) {
        check_case(rig, test);
    }
    CHECK_FALSE(rig.recordings.held);
}

TEST_CASE("Recording claim parsing refuses duplicate fields, fractions, overflows and extra values")
{
    const RecordingLeaseDocuments documents;
    for (const std::string_view body : {"{}", "[]", "{\"channel\":1.5}", "{\"channel\":\"1\"}",
             "{\"channel\":1,\"channel\":2}", "{\"channel\":1,\"x\":0}", "{\"channel\":4294967296}",
             "{\"channel\":0}", "{\"channel\":1}x"}) {
        INFO(body);
        CHECK_FALSE(documents.channel(body));
    }
    CHECK(documents.channel("{\"channel\":4294967295}") == 4294967295u);
}

TEST_CASE("A lease stream uses the recording role, never falls back to the viewer role")
{
    Rig rig{std::string(token)};
    REQUIRE(rig.recordings.take(1));
    httplib::Client client("127.0.0.1", rig.hdhr_port);
    const auto duplicate = client.Get("/auto/v1?lease=" + std::string(fixed_id) + "&lease=" + std::string(fixed_id));
    REQUIRE(duplicate);
    CHECK(duplicate->status == 404);
    const auto conflicting = client.Get("/auto/v1?lease=" + std::string(fixed_id) + "&lease=other");
    REQUIRE(conflicting);
    CHECK(conflicting->status == 404);
    const auto empty = client.Get("/auto/v1?lease=");
    REQUIRE(empty);
    CHECK(empty->status == 404);
    const auto received = client.Get("/auto/v1?lease=" + std::string(fixed_id));
    REQUIRE(received);
    CHECK(received->status == 200);
    CHECK(received->get_header_value("Content-Type") == "video/mp2t");
    CHECK(received->body == std::string(188, 0x47));
    CHECK(rig.recordings.opened == 1);
    CHECK(rig.viewers.opened == 0);
}

TEST_CASE("The system recording id source supplies independent 128-bit values")
{
    SystemRecordingLeaseIds ids;
    std::set<std::array<std::uint8_t,16>> seen;
    for (int index = 0; index < 32; ++index) {
        const auto next = ids.next();
        REQUIRE(next);
        CHECK(seen.insert(*next).second);
    }
}

TEST_CASE("Both local HTTP frontends reject a request outside their size and syntax bounds", "[delivery][hostile]")
{
    Rig rig{std::string(token)};
    for (const auto port : {rig.api_port, rig.hdhr_port}) {
        {
            qvn::testing::LoopbackHttpPeer peer(port);
            REQUIRE(peer.connected());
            REQUIRE(peer.send("GET /" + std::string(9000, 'x') + " HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n"));
            const auto answer = peer.read(3s);
            CHECK(answer.find("HTTP/1.1 4") != std::string::npos);
        }
        {
            qvn::testing::LoopbackHttpPeer peer(port);
            REQUIRE(peer.connected());
            REQUIRE(peer.send("GET  /api/v1/health HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n"));
            const auto answer = peer.read(3s);
            CHECK(answer.find("HTTP/1.1 400") != std::string::npos);
        }
    }
    httplib::Client api("127.0.0.1", rig.api_port);
    const auto oversized = api.Post("/api/v1/recordings/leases",
        httplib::Headers{{"Authorization", "Bearer " + std::string(token)}},
        std::string(HttpDeliveryFrontend::largest_body + 1, 'x'), "application/json");
    REQUIRE(oversized);
    CHECK(oversized->status == 413);
    CHECK_FALSE(rig.recordings.held);
}

TEST_CASE("An incomplete local HTTP request cannot keep a worker for longer than its read bound", "[delivery][hostile]")
{
    Rig rig{std::string(token)};
    qvn::testing::LoopbackHttpPeer partial(rig.api_port);
    REQUIRE(partial.connected());
    REQUIRE(partial.send("POST /api/v1/recordings/leases HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer " +
        std::string(token) + "\r\nContent-Length: 13\r\nContent-Type: application/json\r\n\r\n{"));
    const auto answer = partial.read(3s);
    CHECK(partial.closed());
    CHECK(answer.find("201 Created") == std::string::npos);
    CHECK_FALSE(rig.recordings.held);

    qvn::testing::LoopbackHttpPeer header(rig.hdhr_port);
    REQUIRE(header.connected());
    REQUIRE(header.send("GET /discover.json HTTP/1.1\r\nHost: local"));
    const auto refused = header.read(3s);
    CHECK(header.closed());
    CHECK(refused.find("200 OK") == std::string::npos);
}

TEST_CASE("Both local HTTP frontends preserve response order for two pipelined requests", "[delivery][hostile]")
{
    Rig rig{std::string(token)};
    for (const auto& [port, first, second] : {std::tuple{rig.api_port, "/api/v1/health", "/api/v1/lineup"},
             std::tuple{rig.hdhr_port, "/discover.json", "/lineup.json"}}) {
        qvn::testing::LoopbackHttpPeer peer(port);
        REQUIRE(peer.connected());
        REQUIRE(peer.send("GET " + std::string(first) + " HTTP/1.1\r\nHost: localhost\r\nConnection: keep-alive\r\n\r\nGET " +
            std::string(second) + " HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n"));
        const auto answer = peer.read(3s);
        const auto initial = answer.find("HTTP/1.1 200");
        REQUIRE(initial != std::string::npos);
        CHECK(answer.find("HTTP/1.1 200", initial + 1) != std::string::npos);
        CHECK(answer.ends_with("[]"));
    }
}

TEST_CASE("HDHomeRun rejects ambiguous or malformed Host authorities", "[delivery][hostile]")
{
    Rig rig{std::string(token)};
    httplib::Client client("127.0.0.1", rig.hdhr_port);
    for (const char* host : {"host:zero", "host:65536", "[::1", "host:", "bad..host", "a:b:c"}) {
        const auto answer = client.Get("/discover.json", httplib::Headers{{"Host", host}});
        REQUIRE(answer);
        CHECK(answer->status == 400);
    }
    qvn::testing::LoopbackHttpPeer duplicate(rig.hdhr_port);
    REQUIRE(duplicate.connected());
    REQUIRE(duplicate.send("GET /discover.json HTTP/1.1\r\nHost: localhost\r\nHost: other\r\nConnection: close\r\n\r\n"));
    CHECK(duplicate.read(3s).find("HTTP/1.1 400") != std::string::npos);
}

TEST_CASE("An unrecognized HTTP path is never copied verbatim into the log", "[delivery][hostile]")
{
    Rig rig{std::string(token)};
    const auto response = httplib::Client("127.0.0.1", rig.api_port).Get("/private-placeholder");
    REQUIRE(response);
    CHECK(response->status == 404);
    rig.api.stop();
    rig.hdhr.stop();
    CHECK(rig.output.str().find("private-placeholder") == std::string::npos);
}

TEST_CASE("An HDHomeRun stream stays alive through a four second pause in a local reader", "[delivery][hostile]")
{
    Rig rig{std::string(token)};
    rig.viewers.burst = true;
    {
        qvn::testing::LoopbackHttpPeer peer(rig.hdhr_port, 4096);
        REQUIRE(peer.connected());
        REQUIRE(peer.send("GET /auto/v1 HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n"));
        const auto until = std::chrono::steady_clock::now() + 1s;
        while (rig.viewers.active == 0 && std::chrono::steady_clock::now() < until) {
            std::this_thread::sleep_for(5ms);
        }
        REQUIRE(rig.viewers.active == 1);
        std::this_thread::sleep_for(4s);
        CHECK(rig.viewers.active == 1);
        const auto answer = peer.read(1s);
        CHECK(answer.find("HTTP/1.1 200") != std::string::npos);
        CHECK(answer.size() > 188);
    }
    const auto until = std::chrono::steady_clock::now() + 2s;
    while (rig.viewers.active != 0 && std::chrono::steady_clock::now() < until) {
        std::this_thread::sleep_for(5ms);
    }
    CHECK(rig.viewers.active == 0);
}

TEST_CASE("A local stream reader that never resumes releases its handler within the write deadline", "[delivery][hostile]")
{
    Rig rig{std::string(token)};
    rig.viewers.burst = true;
    qvn::testing::LoopbackHttpPeer peer(rig.hdhr_port, 4096);
    REQUIRE(peer.connected());
    REQUIRE(peer.send("GET /auto/v1 HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n"));
    const auto opened = std::chrono::steady_clock::now() + 1s;
    while (rig.viewers.active == 0 && std::chrono::steady_clock::now() < opened) {
        std::this_thread::sleep_for(5ms);
    }
    REQUIRE(rig.viewers.active == 1);
    const auto health = httplib::Client("127.0.0.1", rig.hdhr_port).Get("/lineup_status.json");
    REQUIRE(health);
    CHECK(health->status == 200);
    const auto deadline = std::chrono::steady_clock::now() + 13s;
    while (rig.viewers.active != 0 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(20ms);
    }
    CHECK(rig.viewers.active == 0);
}
