#include <chrono>
#include <atomic>
#include <thread>
#include <cstdint>
#include <memory>
#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "application/tuned_channel_streams.hpp"
#include "refusal.hpp"

using namespace qvn::application;
using namespace std::chrono_literals;
using qvn::domain::Frequency;
using qvn::domain::ServiceId;
using qvn::domain::TerrestrialMultiplex;

namespace {

// What the fake streams of a case did, in order.
struct Tuners {
    std::vector<std::uint64_t> started;
    std::vector<std::uint64_t> stopped;
    std::optional<TunerError> refusal;
    PacketFanOut* publishing = nullptr;
};

class FakeStream final : public MultiplexStream {
public:
    FakeStream(Tuners& tuners, PacketFanOut& packets) : tuners_(tuners), packets_(packets) {}

    ~FakeStream() override { stop(); }

    std::expected<void, TunerError> start(const qvn::domain::Multiplex& multiplex) override
    {
        if (tuners_.refusal) {
            return std::unexpected(*tuners_.refusal);
        }
        hertz_ = multiplex.frequency().hertz();
        tuners_.started.push_back(*hertz_);
        tuners_.publishing = &packets_;
        return {};
    }

    void stop() override
    {
        if (hertz_) {
            tuners_.stopped.push_back(*std::exchange(hertz_, std::nullopt));
            packets_.close();
        }
    }

private:
    Tuners& tuners_;
    PacketFanOut& packets_;
    std::optional<std::uint64_t> hertz_;
};

// Keeps the bytes equal to the low byte of its service.
class ByteFilter final : public ServiceFilter {
public:
    explicit ByteFilter(ServiceId service) : mark_(static_cast<std::uint8_t>(service.value())) {}

    void filter(std::span<const std::uint8_t> packets, std::vector<std::uint8_t>& kept) override
    {
        std::ranges::copy_if(packets, std::back_inserter(kept), [this](std::uint8_t each) { return each == mark_; });
    }

private:
    std::uint8_t mark_;
};

class FakeFactory final : public ReceptionFactory {
public:
    explicit FakeFactory(Tuners& tuners) : tuners_(tuners) {}

    std::unique_ptr<MultiplexStream> stream(std::size_t, PacketFanOut& packets) override
    {
        return std::make_unique<FakeStream>(tuners_, packets);
    }

    std::unique_ptr<ServiceFilter> filter(ServiceId service) override { return std::make_unique<ByteFilter>(service); }

private:
    Tuners& tuners_;
};

Channel channel(std::uint32_t number, std::uint16_t service, std::shared_ptr<const qvn::domain::Multiplex> carrier)
{
    return Channel{NumberedService{ScannedService{1, 1, ServiceId(service), std::nullopt, "n"}, number}, std::move(carrier)};
}

class SequenceIds final : public RecordingLeaseIds {
public:
    std::optional<std::array<std::uint8_t, 16>> next() override
    {
        std::array<std::uint8_t, 16> bytes{};
        bytes.back() = ++counter_;
        return bytes;
    }
private:
    std::uint8_t counter_ = 0;
};

struct Rig {
    explicit Rig(std::size_t tuner_count = 1, std::size_t backlog = 1024, TunedChannelStreams::Now now = TunedChannelStreams::Clock::now)
        : sharing(tuner_count, 200ms), streams(lineup, sharing, factory, ids, backlog, std::move(now))
    {
        lineup.replace({channel(1, 1, first), channel(2, 2, first), channel(3, 3, second)});
    }

    void publish(std::vector<std::uint8_t> bytes) const { tuners.publishing->publish(bytes); }

    std::shared_ptr<const TerrestrialMultiplex> first = std::make_shared<TerrestrialMultiplex>(Frequency::from_hertz(546'000'000).value(), 8'000'000u, std::nullopt);
    std::shared_ptr<const TerrestrialMultiplex> second = std::make_shared<TerrestrialMultiplex>(Frequency::from_hertz(682'000'000).value(), 8'000'000u, std::nullopt);
    Tuners tuners;
    FakeFactory factory{tuners};
    Lineup lineup;
    MultiplexSharing sharing;
    SequenceIds ids;
    TunedChannelStreams streams;
};

} // namespace

TEST_CASE("Two viewers of one multiplex share its tuner and each reads its own service", "[application][channels]")
{
    Rig rig;
    const auto one = rig.streams.open(1);
    const auto two = rig.streams.open(2);
    REQUIRE(one.has_value());
    REQUIRE(two.has_value());

    rig.publish({1, 2, 2, 9, 1});

    CHECK(rig.tuners.started == std::vector<std::uint64_t>{546'000'000});
    CHECK((*one)->read(0ms).value() == std::vector<std::uint8_t>{1, 1});
    CHECK((*two)->read(0ms).value() == std::vector<std::uint8_t>{2, 2});
}

TEST_CASE("The tuner stops when its last viewer leaves, not its first", "[application][channels]")
{
    Rig rig;
    auto one = rig.streams.open(1);
    auto two = rig.streams.open(2);

    one->reset();
    CHECK(rig.tuners.stopped.empty());
    rig.publish({2});
    CHECK((*two)->read(0ms).value() == std::vector<std::uint8_t>{2});

    two->reset();
    CHECK(rig.tuners.stopped == std::vector<std::uint64_t>{546'000'000});
    CHECK_FALSE(rig.sharing.locked_to(0).has_value());
}

TEST_CASE("A channel of another multiplex is refused while the only tuner is held, and opens once it is free", "[application][channels]")
{
    Rig rig;
    auto held = rig.streams.open(1);

    CHECK(refusal_of(rig.streams.open(3)) == ChannelOpenError::tuner_busy);
    CHECK(rig.tuners.started.size() == 1);

    held->reset();
    const auto other = rig.streams.open(3);
    CHECK(other.has_value());
    CHECK(rig.tuners.started == std::vector<std::uint64_t>{546'000'000, 682'000'000});
}

TEST_CASE("A second tuner takes the second multiplex", "[application][channels]")
{
    Rig rig(2);

    const auto one = rig.streams.open(1);
    const auto other = rig.streams.open(3);

    CHECK(one.has_value());
    CHECK(other.has_value());
    CHECK(rig.tuners.started == std::vector<std::uint64_t>{546'000'000, 682'000'000});
}

TEST_CASE("A number the line-up does not hold opens nothing and holds no tuner", "[application][channels]")
{
    Rig rig;

    CHECK(refusal_of(rig.streams.open(0)) == ChannelOpenError::unknown_channel);
    CHECK(refusal_of(rig.streams.open(4)) == ChannelOpenError::unknown_channel);
    CHECK(rig.tuners.started.empty());
    CHECK_FALSE(rig.sharing.locked_to(0).has_value());
}

TEST_CASE("A tuner that does not lock names why and is left free", "[application][channels]")
{
    Rig rig;
    for (const auto& [reason, refusal] : {std::pair{TunerError::no_signal, ChannelOpenError::no_signal},
             std::pair{TunerError::busy, ChannelOpenError::tuner_busy}, std::pair{TunerError::gone, ChannelOpenError::failed},
             std::pair{TunerError::failed, ChannelOpenError::failed}, std::pair{TunerError::plp_required, ChannelOpenError::plp_required}, std::pair{TunerError::plp_unsupported, ChannelOpenError::plp_unsupported}}) {
        rig.tuners.refusal = reason;

        CHECK(refusal_of(rig.streams.open(1)) == refusal);
        CHECK_FALSE(rig.sharing.locked_to(0).has_value());
    }

    rig.tuners.refusal.reset();
    CHECK(rig.streams.open(3).has_value());
}

TEST_CASE("A recording that takes the tuner ends the viewer, and the next viewer gets the recording's multiplex", "[application][channels]")
{
    Rig rig;
    const auto viewer = rig.streams.open(1);
    REQUIRE(viewer.has_value());

    const auto recording = rig.sharing.lease<RecordingClaim>(MultiplexKeyReader().read(*rig.second));
    REQUIRE(recording.has_value());
    CHECK(refusal_of((*viewer)->read(0ms)) == StreamEnd::source_ended);

    const auto joined = rig.streams.open(3);
    REQUIRE(joined.has_value());
    CHECK(rig.tuners.stopped == std::vector<std::uint64_t>{546'000'000});
    CHECK(rig.tuners.started == std::vector<std::uint64_t>{546'000'000, 682'000'000});
    rig.publish({3});
    CHECK((*joined)->read(0ms).value() == std::vector<std::uint8_t>{3});
    CHECK(refusal_of(rig.streams.open(1)) == ChannelOpenError::tuner_busy);
}

TEST_CASE("A viewer whose service sends nothing reads idle, and the end of the source after it", "[application][channels]")
{
    Rig rig;
    const auto viewer = rig.streams.open(1);
    REQUIRE(viewer.has_value());
    rig.publish({2, 2, 2});

    CHECK(refusal_of((*viewer)->read(1ms)) == StreamEnd::idle);

    rig.tuners.publishing->close();
    CHECK(refusal_of((*viewer)->read(0ms)) == StreamEnd::source_ended);
}

TEST_CASE("A viewer that falls behind is cut off while the other keeps its channel", "[application][channels]")
{
    Rig rig(1, 4);
    const auto slow = rig.streams.open(1);
    const auto quick = rig.streams.open(2);
    REQUIRE(slow.has_value());
    REQUIRE(quick.has_value());

    rig.publish({1, 2, 1, 2});
    CHECK((*quick)->read(0ms).value().size() == 2);
    rig.publish({2});

    CHECK(refusal_of((*slow)->read(0ms)) == StreamEnd::too_slow);
    CHECK((*quick)->read(0ms).value() == std::vector<std::uint8_t>{2});
}

TEST_CASE("A line-up leaves out a channel without a carrier and the second of two with one number", "[application][lineup]")
{
    Rig rig;

    rig.lineup.replace({channel(5, 1, rig.first), channel(5, 2, rig.second), channel(6, 3, nullptr)});

    REQUIRE(rig.lineup.services().size() == 1);
    CHECK(rig.lineup.channel(5)->numbered.service.service == ServiceId(1));
    CHECK_FALSE(rig.lineup.channel(6).has_value());
}
TEST_CASE("A recording lease holds its multiplex and keeps same-multiplex viewers", "[application][recordings]")
{
    Rig rig;
    const auto viewer = rig.streams.open(1);
    REQUIRE(viewer);
    const auto lease = rig.streams.take(2);
    REQUIRE(lease);
    CHECK(lease->channel == 2);
    CHECK(lease->tuner == 0);
    REQUIRE(lease->id.size() == 32);
    CHECK(std::ranges::all_of(lease->id, [](char digit) {
        return (digit >= '0' && digit <= '9') || (digit >= 'a' && digit <= 'f');
    }));
    CHECK(refusal_of(rig.streams.take(3)) == ChannelOpenError::tuner_busy);
    CHECK(refusal_of(rig.streams.open(1, lease->id)) == ChannelOpenError::lease_channel_mismatch);
    const auto recording = rig.streams.open(2, lease->id);
    REQUIRE(recording);
    rig.publish({1, 2, 1, 2});
    CHECK((*viewer)->read(0ms).value() == std::vector<std::uint8_t>{1, 1});
    CHECK((*recording)->read(0ms).value() == std::vector<std::uint8_t>{2, 2});
    CHECK(rig.tuners.started.size() == 1);
    REQUIRE(rig.streams.release(lease->id));
    CHECK(refusal_of(rig.streams.release(lease->id)) == ChannelOpenError::lease_unknown);
    CHECK(refusal_of((*recording)->read(0ms)) == StreamEnd::source_ended);
    rig.publish({1});
    CHECK((*viewer)->read(0ms).value() == std::vector<std::uint8_t>{1});
}

TEST_CASE("Taking a recording lease stops a viewer on another multiplex before opening the recording", "[application][recordings]")
{
    Rig rig;
    const auto viewer = rig.streams.open(1);
    REQUIRE(viewer);
    const auto lease = rig.streams.take(3);
    REQUIRE(lease);
    CHECK(rig.tuners.stopped == std::vector<std::uint64_t>{546'000'000});
    CHECK(refusal_of((*viewer)->read(0ms)) == StreamEnd::source_ended);
    const auto recording = rig.streams.open(3, lease->id);
    REQUIRE(recording);
    CHECK(rig.tuners.started == std::vector<std::uint64_t>{546'000'000, 682'000'000});
    CHECK(refusal_of(rig.streams.open(1)) == ChannelOpenError::tuner_busy);
    REQUIRE(rig.streams.release(lease->id));
    CHECK(rig.tuners.stopped == std::vector<std::uint64_t>{546'000'000, 682'000'000});
    CHECK(refusal_of((*recording)->read(0ms)) == StreamEnd::source_ended);
    CHECK(rig.sharing.reserve().has_value());
}

TEST_CASE("An unstarted recording claim expires at sixty seconds but an opened recording does not", "[application][recordings]")
{
    std::atomic<int> seconds{0};
    Rig rig(1, 1024, [&] { return TunedChannelStreams::Clock::time_point(std::chrono::seconds(seconds.load())); });
    CHECK(refusal_of(rig.streams.take(0)) == ChannelOpenError::unknown_channel);
    const auto first = rig.streams.take(1);
    REQUIRE(first);
    seconds = 59;
    REQUIRE(rig.streams.list().size() == 1);
    CHECK(refusal_of(rig.streams.take(3)) == ChannelOpenError::tuner_busy);
    seconds = 60;
    CHECK(rig.streams.list().empty());
    CHECK(refusal_of(rig.streams.open(1, first->id)) == ChannelOpenError::lease_unknown);
    const auto second = rig.streams.take(3);
    REQUIRE(second);
    CHECK(second->id != first->id);
    seconds = 119;
    const auto active = rig.streams.open(3, second->id);
    REQUIRE(active);
    seconds = 300;
    REQUIRE(rig.streams.list().size() == 1);
    CHECK(rig.streams.list().front().id == second->id);
    CHECK(refusal_of(rig.streams.take(1)) == ChannelOpenError::tuner_busy);
}

TEST_CASE("Concurrent expiry and open at the deadline cannot reclaim an expired recording", "[application][recordings]")
{
    std::atomic<int> seconds{0};
    Rig rig(1, 1024, [&] { return TunedChannelStreams::Clock::time_point(std::chrono::seconds(seconds.load())); });
    const auto lease = rig.streams.take(1);
    REQUIRE(lease);
    seconds = 60;
    std::atomic<bool> expired{false};
    std::jthread listing([&] { expired = rig.streams.list().empty(); });
    const auto opened = rig.streams.open(1, lease->id);
    listing.join();
    CHECK(expired);
    CHECK(refusal_of(opened) == ChannelOpenError::lease_unknown);
    CHECK(rig.sharing.reserve().has_value());
}

TEST_CASE("Two recordings of one multiplex keep independent claims and the same reception", "[application][recordings]")
{
    Rig rig;
    const auto first = rig.streams.take(1);
    const auto second = rig.streams.take(2);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first->tuner == second->tuner);
    CHECK(first->id != second->id);
    const auto one = rig.streams.open(1, first->id);
    const auto two = rig.streams.open(2, second->id);
    REQUIRE(one);
    REQUIRE(two);
    CHECK(rig.tuners.started == std::vector<std::uint64_t>{546'000'000});
    REQUIRE(rig.streams.release(first->id));
    CHECK(rig.tuners.stopped.empty());
    CHECK(refusal_of((*one)->read(0ms)) == StreamEnd::source_ended);
    rig.publish({1, 2, 2});
    CHECK((*two)->read(0ms).value() == std::vector<std::uint8_t>{2, 2});
    REQUIRE(rig.streams.release(second->id));
    CHECK(rig.tuners.stopped == std::vector<std::uint64_t>{546'000'000});
}

TEST_CASE("Releasing a recording wakes a blocked stream reader and returns its tuner once", "[application][recordings]")
{
    Rig rig;
    const auto taken = rig.streams.take(1);
    REQUIRE(taken);
    auto stream = rig.streams.open(1, taken->id);
    REQUIRE(stream);
    std::atomic<bool> reading{false};
    std::optional<StreamEnd> ended;
    std::jthread reader([&] {
        reading = true;
        const auto read = (*stream)->read(1s);
        if (!read) {
            ended = read.error();
        }
    });
    while (!reading) {
        std::this_thread::yield();
    }
    std::this_thread::sleep_for(10ms);
    REQUIRE(rig.streams.release(taken->id));
    reader.join();
    CHECK(ended == StreamEnd::source_ended);
    CHECK(rig.tuners.stopped.size() == 1);
    CHECK(refusal_of(rig.streams.release(taken->id)) == ChannelOpenError::lease_unknown);
    CHECK(rig.tuners.stopped.size() == 1);
    CHECK(rig.sharing.reserve());
}

TEST_CASE("A scan can reserve the only tuner when an unused recording expires", "[application][recordings]")
{
    std::atomic<int> seconds{0};
    Rig rig(1, 1024, [&] { return TunedChannelStreams::Clock::time_point(std::chrono::seconds(seconds.load())); });
    REQUIRE(rig.streams.take(1));
    seconds = 59;
    CHECK(refusal_of(rig.sharing.reserve()) == LeaseError::tuner_busy);
    seconds = 60;
    CHECK(rig.streams.list().empty());
    CHECK(rig.sharing.reserve());
}
