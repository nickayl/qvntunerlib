#include "../support/recording_telemetry.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <memory>

#include <catch2/catch_test_macros.hpp>

#include "adapters/packetinput/packet_input.hpp"

using namespace qvn;
using namespace std::chrono_literals;

namespace {

class Events final : public application::EventReading {
public:
    explicit Events(std::atomic<unsigned>& batches) : batches_(batches) {}
    void read(std::span<const std::uint8_t>) override { ++batches_; }
private:
    std::atomic<unsigned>& batches_;
};

class Decoder final : public application::MultiplexDecoding {
public:
    std::unique_ptr<application::ServiceFilter> filter(domain::ServiceId) const override { return {}; }
    std::unique_ptr<application::EventReading> events(application::GuideStore&) const override
    {
        return std::make_unique<Events>(batches);
    }
    std::expected<std::vector<application::ScannedService>, application::TunerError> services(std::span<const std::uint8_t>) const override
    {
        return std::unexpected(application::TunerError::no_signal);
    }
    mutable std::atomic<unsigned> batches{0};
};

class Session final {
public:
    Session(const std::string&, std::size_t, std::chrono::milliseconds) {}
    std::expected<void, application::TunerError> start(const domain::Multiplex&) { return {}; }
    void stop() {}
    std::expected<application::SignalReading, application::TunerError> signal() { return application::SignalReading{true, {}, {}}; }
    std::span<const std::uint8_t> packets()
    {
        ++reads_;
        if (reads_ == 2) {
            bytes_[0] = bytes_[188] = 0x47;
            return bytes_;
        }
        if (reads_ == 1) {
            bytes_[0] = 0x47;
            return bytes_;
        }
        return {};
    }
private:
    unsigned reads_ = 0;
    std::array<std::uint8_t, 376> bytes_{};
};

static_assert(adapters::PacketInputSession<Session>);

}

TEST_CASE("A packet input does not send a corrupt batch to the decoder or a viewer")
{
    auto decoder = std::make_shared<Decoder>();
    application::BackendRequest request{"fake", 10ms, decoder};
    application::PacketFanOut fanout(1024);
    auto reader = fanout.subscribe();
    qvn::testing::RecordingTelemetry telemetry;
    application::GuideStore events(1, telemetry);
    application::SignalBoard signal(1);
    adapters::PacketInputStream<Session> stream(request, 0, fanout, events, signal);
    const domain::AtscMultiplex multiplex(*domain::Frequency::from_hertz(546'000'000));
    REQUIRE(stream.start(multiplex));
    const auto received = reader->read(2s);
    REQUIRE(received);
    CHECK(received->size() == 376);
    CHECK((*received)[0] == 0x47);
    CHECK((*received)[188] == 0x47);
    stream.stop();
    CHECK(decoder->batches == 1);
    CHECK_FALSE(signal.read(0));
    CHECK(reader->read(10ms).error() == application::StreamEnd::source_ended);
}

TEST_CASE("A packet input without decoding refuses before it starts the session")
{
    application::BackendRequest request{"unused", 10ms};
    adapters::PacketInputTuner<Session> tuner(request, 0);
    CHECK(tuner.tune(domain::AtscMultiplex(*domain::Frequency::from_hertz(546'000'000))).error() == application::TunerError::failed);
    CHECK(tuner.read_services().error() == application::TunerError::failed);
}

namespace {

class ScriptedSession final {
public:
    ScriptedSession(std::string source, std::size_t, std::chrono::milliseconds) : script_(std::move(source)) {}
    std::expected<void, application::TunerError> start(const domain::Multiplex&)
    {
        if (script_ == "busy") {
            return std::unexpected(application::TunerError::busy);
        }
        bytes_.fill(0x47);
        return {};
    }
    void stop() {}
    std::expected<application::SignalReading, application::TunerError> signal()
    {
        ++signals_;
        if ((script_ == "recover" && signals_ == 1) || (script_ == "lost" && signals_ > 1)) {
            return std::unexpected(application::TunerError::gone);
        }
        return application::SignalReading{true, {}, {}};
    }
    std::span<const std::uint8_t> packets()
    {
        ++reads;
        if (script_ == "misaligned") {
            return std::span(bytes_).first(189);
        }
        if (script_ == "silent" || script_ == "lost" || (script_ == "recover" && (signals_ < 2 || delivered_))) {
            return {};
        }
        if (script_ == "blocking") {
            std::this_thread::sleep_for(5ms);
            return {};
        }
        delivered_ = true;
        return bytes_;
    }
    inline static std::atomic<unsigned> reads{0};
private:
    std::string script_;
    unsigned signals_ = 0;
    bool delivered_ = false;
    std::array<std::uint8_t, 188 * 500> bytes_{};
};

class ScanDecoder final : public application::MultiplexDecoding {
public:
    explicit ScanDecoder(bool succeeds) : succeeds_(succeeds) {}
    std::unique_ptr<application::ServiceFilter> filter(domain::ServiceId) const override { return {}; }
    std::unique_ptr<application::EventReading> events(application::GuideStore&) const override { return {}; }
    std::expected<std::vector<application::ScannedService>, application::TunerError> services(std::span<const std::uint8_t> bytes) const override
    {
        greatest = std::max(greatest, bytes.size());
        if (succeeds_ && !bytes.empty()) {
            return std::vector<application::ScannedService>{{1, 2, domain::ServiceId(3), {}, "Found"}};
        }
        return std::unexpected(application::TunerError::no_signal);
    }
    mutable std::size_t greatest = 0;
private:
    bool succeeds_;
};

const domain::AtscMultiplex carrier(*domain::Frequency::from_hertz(546'000'000));

}

TEST_CASE("A scan never spins on incomplete batches and never asks its decoder to read them")
{
    auto decoder = std::make_shared<ScanDecoder>(false);
    ScriptedSession::reads = 0;
    adapters::PacketInputTuner<ScriptedSession> tuner({"misaligned", 10ms, decoder}, 0, {40ms, 5ms, 5ms, 5ms});
    REQUIRE(tuner.tune(carrier));
    const auto result = tuner.read_services();
    REQUIRE_FALSE(result);
    CHECK(result.error() == application::TunerError::no_signal);
    CHECK(decoder->greatest == 0);
    CHECK(ScriptedSession::reads < 30);
}

TEST_CASE("A scan returns early when services appear, and caps the captured packet count")
{
    auto decoder = std::make_shared<ScanDecoder>(true);
    adapters::PacketInputTuner<ScriptedSession> early({"fast", 10ms, decoder}, 0, {1s, 2ms, 5ms, 1ms});
    REQUIRE(early.tune(carrier));
    const auto began = std::chrono::steady_clock::now();
    REQUIRE(early.read_services());
    CHECK(std::chrono::steady_clock::now() - began < 500ms);
    auto absent = std::make_shared<ScanDecoder>(false);
    adapters::PacketInputTuner<ScriptedSession> cap({"fast", 10ms, absent}, 0, {1s, 5ms, 5ms, 1ms});
    REQUIRE(cap.tune(carrier));
    REQUIRE_FALSE(cap.read_services());
    CHECK(absent->greatest == 188 * 100'000);
}

TEST_CASE("A packet input stream survives one status failure but closes after consecutive failures")
{
    auto decoder = std::make_shared<Decoder>();
    qvn::testing::RecordingTelemetry telemetry;
    application::GuideStore events(1, telemetry);
    application::SignalBoard board(1);
    application::PacketFanOut recovering(1'000'000);
    auto reader = recovering.subscribe();
    adapters::PacketInputStream<ScriptedSession> stream({"recover", 10ms, decoder}, 0, recovering, events, board,
        {20ms, 1ms, 5ms, 1ms});
    REQUIRE(stream.start(carrier));
    REQUIRE(reader->read(100ms));
    stream.stop();
    stream.stop();
    REQUIRE_FALSE(stream.start(carrier));
    CHECK_FALSE(board.read(0));

    application::PacketFanOut lost(1024);
    auto waiting = lost.subscribe();
    adapters::PacketInputStream<ScriptedSession> ending({"lost", 10ms, decoder}, 0, lost, events, board,
        {20ms, 1ms, 5ms, 1ms});
    REQUIRE(ending.start(carrier));
    const auto result = waiting->read(1s);
    REQUIRE_FALSE(result);
    CHECK(result.error() == application::StreamEnd::source_ended);
    ending.stop();
    CHECK_FALSE(board.read(0));
}

TEST_CASE("A refused or idle packet input does not keep a worker after stopping")
{
    auto decoder = std::make_shared<Decoder>();
    qvn::testing::RecordingTelemetry telemetry;
    application::GuideStore events(1, telemetry);
    application::SignalBoard board(1);
    application::PacketFanOut packets(1024);
    adapters::PacketInputStream<ScriptedSession> busy({"busy", 1ms, decoder}, 0, packets, events, board);
    const auto refused = busy.start(carrier);
    REQUIRE_FALSE(refused);
    CHECK(refused.error() == application::TunerError::busy);
    busy.stop();
    adapters::PacketInputStream<ScriptedSession> blocking({"blocking", 1ms, decoder}, 0, packets, events, board,
        {20ms, 1ms, 5ms, 1ms});
    REQUIRE(blocking.start(carrier));
    const auto began = std::chrono::steady_clock::now();
    blocking.stop();
    CHECK(std::chrono::steady_clock::now() - began < 100ms);
    CHECK_FALSE(blocking.start(carrier));
}

TEST_CASE("A packet input without decoding does not return an absent filter across the port")
{
    qvn::testing::RecordingTelemetry telemetry;
    application::GuideStore guide(1, telemetry);
    application::SignalBoard signal(1);
    adapters::PacketInputReception<Session> reception({"unused", 10ms}, guide, signal);
    CHECK_THROWS_AS(reception.filter(domain::ServiceId(1)), std::logic_error);
}
