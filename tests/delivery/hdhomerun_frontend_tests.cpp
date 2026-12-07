#include <atomic>
#include <chrono>
#include <deque>
#include <fstream>
#include <nlohmann/json.hpp>
#include <memory>
#include <mutex>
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
    qvn::application::LineupOrigin origin() const override { return listed.empty() ? qvn::application::LineupOrigin::empty : qvn::application::LineupOrigin::scanned; }

    std::vector<NumberedService> listed;
};

/// @brief Returns queued test packets and the configured stream end.
class QueuedStream final : public qvn::application::ChannelStream {
public:
    QueuedStream(std::deque<std::vector<std::uint8_t>> chunks, qvn::application::StreamEnd end, std::atomic<int>& open)
        : chunks_(std::move(chunks)), end_(end), open_(open)
    {
        ++open_;
    }

    ~QueuedStream() override { --open_; }

    std::expected<std::vector<std::uint8_t>, qvn::application::StreamEnd> read(std::chrono::milliseconds) override
    {
        if (chunks_.empty()) {
            return std::unexpected(end_);
        }
        auto next = std::move(chunks_.front());
        chunks_.pop_front();
        return next;
    }

private:
    std::deque<std::vector<std::uint8_t>> chunks_;
    qvn::application::StreamEnd end_;
    std::atomic<int>& open_;
};

class FakeStreams final : public qvn::application::ChannelStreams {
public:
    std::expected<std::unique_ptr<qvn::application::ChannelStream>, qvn::application::ChannelOpenError> open(std::uint32_t number) override
    {
        asked.push_back(number);
        if (refusal) {
            return std::unexpected(*refusal);
        }
        return std::make_unique<QueuedStream>(chunks, end, open_streams);
    }

    std::vector<std::uint32_t> asked;
    std::optional<qvn::application::ChannelOpenError> refusal;
    std::deque<std::vector<std::uint8_t>> chunks;
    qvn::application::StreamEnd end = qvn::application::StreamEnd::source_ended;
    std::atomic<int> open_streams{0};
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
    FakeStreams streams;
    qvn::application::DisabledRecordingLeases recordings;
    HdHomeRunFrontend frontend{DeviceIdentity{"10AB12CD", "Quven tuner", "", 1}, lineup, streams, recordings, logger};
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
    // Serving ends first: its threads write the log read below.
    rig.frontend.stop();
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
    // Serving ends first: its threads write the log read below.
    second.frontend.stop();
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

    CHECK_THAT(rig.written.str(), ContainsSubstring("[debug]") && ContainsSubstring("delivery_frontend.cpp:") && ContainsSubstring("HDHomeRun GET /discover.json -> 200"));
}
TEST_CASE("A channel is streamed as a transport stream until its source ends, and the tuner is given back", "[delivery][frontend][stream]")
{
    Rig rig;
    rig.streams.chunks = {std::vector<std::uint8_t>(188, 0x47), std::vector<std::uint8_t>(376, 0x11)};
    const auto port = rig.frontend.start("127.0.0.1", 0).value();
    httplib::Client client("127.0.0.1", port);

    const auto answer = client.Get("/auto/v7");

    REQUIRE(answer);
    CHECK(answer->status == 200);
    CHECK(answer->get_header_value("Content-Type") == "video/mp2t");
    CHECK(answer->body == std::string(188, '\x47') + std::string(376, '\x11'));
    CHECK(rig.streams.asked == std::vector<std::uint32_t>{7});
    // The stream is released after the client has its answer.
    rig.frontend.stop();
    CHECK(rig.streams.open_streams == 0);
}

TEST_CASE("A channel whose tuners are all held is refused as an HDHomeRun refuses it", "[delivery][frontend][stream]")
{
    Rig rig;
    rig.streams.refusal = qvn::application::ChannelOpenError::tuner_busy;
    const auto port = rig.frontend.start("127.0.0.1", 0).value();
    httplib::Client client("127.0.0.1", port);

    const auto answer = client.Get("/auto/v1");

    REQUIRE(answer);
    CHECK(answer->status == 503);
    CHECK(answer->get_header_value("X-HDHomeRun-Error") == "805 All Tuners In Use");
    // Serving ends first: its threads write the log read below.
    rig.frontend.stop();
    CHECK_THAT(rig.written.str(), ContainsSubstring("tuner.busy"));
}

TEST_CASE("A channel the line-up does not hold is not found, and one without signal is unavailable", "[delivery][frontend][stream]")
{
    Rig rig;
    const auto port = rig.frontend.start("127.0.0.1", 0).value();
    httplib::Client client("127.0.0.1", port);

    rig.streams.refusal = qvn::application::ChannelOpenError::unknown_channel;
    const auto unknown = client.Get("/auto/v999");
    rig.streams.refusal = qvn::application::ChannelOpenError::no_signal;
    const auto silent = client.Get("/auto/v1");

    REQUIRE(unknown);
    CHECK(unknown->status == 404);
    REQUIRE(silent);
    CHECK(silent->status == 503);
    CHECK(silent->get_header_value("X-HDHomeRun-Error").empty());
}

TEST_CASE("An address that names no channel number never reaches the tuner", "[delivery][frontend][stream]")
{
    Rig rig;
    const auto port = rig.frontend.start("127.0.0.1", 0).value();
    httplib::Client client("127.0.0.1", port);

    for (const char* path : {"/auto/v", "/auto/v-1", "/auto/v1x", "/auto/v123456", "/auto/v1/..", "/auto/1"}) {
        const auto answer = client.Get(path);
        REQUIRE(answer);
        CHECK(answer->status == 404);
    }

    CHECK(rig.streams.asked.empty());
}

TEST_CASE("A viewer who leaves an idle channel gives the tuner back", "[delivery][frontend][stream]")
{
    Rig rig;
    rig.streams.chunks = {std::vector<std::uint8_t>(188, 0x47)};
    rig.streams.end = qvn::application::StreamEnd::idle;
    const auto port = rig.frontend.start("127.0.0.1", 0).value();
    {
        httplib::Client client("127.0.0.1", port);
        const auto answer = client.Get("/auto/v1", [](const char*, std::size_t) { return false; });
        CHECK_FALSE(answer);
    }

    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (rig.streams.open_streams != 0 && std::chrono::steady_clock::now() < until) {
        std::this_thread::yield();
    }
    CHECK(rig.streams.open_streams == 0);
}

TEST_CASE("A viewer cut off for being slow sees the stream end", "[delivery][frontend][stream]")
{
    Rig rig;
    rig.streams.chunks = {std::vector<std::uint8_t>(188, 0x47)};
    rig.streams.end = qvn::application::StreamEnd::too_slow;
    const auto port = rig.frontend.start("127.0.0.1", 0).value();
    httplib::Client client("127.0.0.1", port);

    const auto answer = client.Get("/auto/v1");

    REQUIRE(answer);
    CHECK(answer->body.size() == 188);
    // Serving ends first: its threads write the log read below.
    rig.frontend.stop();
    CHECK_THAT(rig.written.str(), ContainsSubstring("stream.too_slow"));
    CHECK(rig.streams.open_streams == 0);
}

TEST_CASE("The HDHomeRun stream names a pipe refusal in the shared contract", "[delivery][frontend][stream]")
{
    std::ifstream file(QVN_CONTRACT_DIR "/nativeApiCases.json");
    const auto contract = nlohmann::json::parse(file);
    Rig rig;
    const auto port = rig.frontend.start("127.0.0.1", 0).value();
    httplib::Client client("127.0.0.1", port);
    for (const auto& entry : contract.at("streamRefusals")) {
        const auto code = entry.at("code").get<std::string>();
        rig.streams.refusal = code == "tuner.plp_required" ? qvn::application::ChannelOpenError::plp_required
            : qvn::application::ChannelOpenError::plp_unsupported;
        const auto answer = client.Get("/auto/v1");
        REQUIRE(answer);
        CHECK(answer->status == entry.at("status").get<int>());
        CHECK(answer->body == entry.at("body").get<std::string>());
    }
}
