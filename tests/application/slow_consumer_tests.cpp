#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "application/tuned_channel_streams.hpp"

namespace {
using namespace qvn;
using namespace std::chrono_literals;
constexpr std::size_t packet_size = 188;
using Bytes = std::vector<std::uint8_t>;

class PacedSource final : public application::MultiplexStream {
public:
    PacedSource(application::PacketFanOut& packets, application::PacketFanOut*& active, unsigned& starts, unsigned& stops)
        : packets_(packets), active_(active), starts_(starts), stops_(stops) {}
    ~PacedSource() override { stop(); }
    std::expected<void, application::TunerError> start(const domain::Multiplex&) override
    {
        active_ = &packets_; ++starts_; running_ = true; return {};
    }
    void stop() override
    {
        if (running_) { running_ = false; ++stops_; active_ = nullptr; packets_.close(); }
    }
private:
    application::PacketFanOut& packets_;
    application::PacketFanOut*& active_;
    unsigned& starts_;
    unsigned& stops_;
    bool running_ = false;
};

class SelectedPackets final : public application::ServiceFilter {
public:
    // The fixture source has exactly one service.
    void filter(std::span<const std::uint8_t> packets, Bytes& kept) override { kept.insert(kept.end(), packets.begin(), packets.end()); }
};

class PacedFactory final : public application::ReceptionFactory {
public:
    std::unique_ptr<application::MultiplexStream> stream(std::size_t, application::PacketFanOut& packets) override
    { return std::make_unique<PacedSource>(packets, active, starts, stops); }
    std::unique_ptr<application::ServiceFilter> filter(domain::ServiceId) override { return std::make_unique<SelectedPackets>(); }
    application::PacketFanOut* active = nullptr;
    unsigned starts = 0;
    unsigned stops = 0;
};

class NoRecordingIds final : public application::RecordingLeaseIds {
public:
    std::optional<std::array<std::uint8_t, 16>> next() override { return std::nullopt; }
};

Bytes sample(unsigned sequence)
{
    Bytes packet(packet_size, static_cast<std::uint8_t>(sequence));
    packet[0] = 0x47; packet[1] = 0x01; packet[2] = 0x10;
    packet[3] = static_cast<std::uint8_t>(0x10 | (sequence & 0x0f));
    return packet;
}

} // namespace

TEST_CASE("A slow viewer loses its bounded subscription while a fast viewer receives every packet and releases the tuner", "[application][channels][slow-consumer]")
{
    const auto carrier = std::make_shared<domain::TerrestrialMultiplex>(domain::Frequency::from_hertz(546000000).value(), 8000000, std::nullopt);
    application::Lineup lineup;
    lineup.replace({{{application::ScannedService{1, 1, domain::ServiceId(1), std::nullopt, "Fixture"}, 1}, carrier}});
    application::MultiplexSharing sharing(1, 200ms);
    PacedFactory factory;
    NoRecordingIds ids;
    application::TunedChannelStreams streams(lineup, sharing, factory, ids, packet_size * 2);
    auto slow = streams.open(1);
    auto fast = streams.open(1);
    REQUIRE(slow.has_value());
    REQUIRE(fast.has_value());
    REQUIRE(factory.active != nullptr);
    CHECK(factory.starts == 1);
    auto& fanout = *factory.active;
    // Exactly the bound is permitted. The next packet cuts off only the laggard.
    for (unsigned at = 0; at < 2; ++at) {
        fanout.publish(sample(at));
        REQUIRE((*fast)->read(100ms).value() == sample(at));
        CHECK(fanout.readers() == 2);
    }
    fanout.publish(sample(2));
    REQUIRE((*fast)->read(100ms).value() == sample(2));
    CHECK(fanout.readers() == 1);
    auto cutoff = (*slow)->read(100ms);
    REQUIRE_FALSE(cutoff.has_value());
    CHECK(cutoff.error() == application::StreamEnd::too_slow);
    slow->reset();
    CHECK(factory.stops == 0);

    std::atomic<unsigned> consumed = 2;
    {
        const std::jthread producer([&](std::stop_token stop) {
            for (unsigned at = 3; at <= 100; ++at) {
                while (consumed.load() < at - 1 && !stop.stop_requested()) { std::this_thread::yield(); }
                if (stop.stop_requested()) { return; }
                fanout.publish(sample(at));
            }
        });
        for (unsigned at = 3; at <= 100; ++at) {
            const auto received = (*fast)->read(500ms);
            REQUIRE(received.has_value());
            CHECK(*received == sample(at));
            consumed.store(at);
        }
    }
    CHECK(factory.starts == 1);
    CHECK(factory.stops == 0);
    auto witness = sharing.lease<application::RecordingClaim>(application::MultiplexKeyReader().read(*carrier));
    REQUIRE(witness.has_value());
    CHECK_FALSE(sharing.last(*witness));
    fast->reset();
    CHECK(sharing.last(*witness));
    CHECK(factory.stops == 1);
    witness = std::unexpected(application::LeaseError::tuner_busy);
    CHECK_FALSE(sharing.locked_to(0).has_value());
    CHECK(sharing.reserve().has_value());
}
