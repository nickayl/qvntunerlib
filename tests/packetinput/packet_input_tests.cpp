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
    application::GuideStore events(1);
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
