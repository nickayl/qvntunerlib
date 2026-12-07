#include <array>
#include <atomic>
#include <chrono>
#include <format>
#include <thread>

#include <catch2/catch_test_macros.hpp>
#include <spdlog/spdlog.h>

#include "adapters/satip/satip_session.hpp"
#include "application/tuned_channel_streams.hpp"
#include "delivery/satip_announcement.hpp"
#include "delivery/satip_description_frontend.hpp"
#include "delivery/satip_frontend.hpp"
#include "delivery/satip_tuning.hpp"
#include "delivery/system_recording_lease_ids.hpp"

using namespace qvn;
using namespace std::chrono_literals;

namespace {

/// @brief Publishes whole TS packets until reception stops.
class Reception final : public application::MultiplexStream {
public:
    Reception(application::PacketFanOut& packets, application::SignalBoard& signal, std::atomic<unsigned>& starts)
        : packets_(packets), signal_(signal), starts_(starts) {}
    ~Reception() override { stop(); }

    std::expected<void, application::TunerError> start(const domain::Multiplex&) override
    {
        ++starts_;
        signal_.publish(0, {true, application::SignalMeasure{200, application::SignalUnit::counter},
            std::nullopt, application::SignalMeasure{80, application::SignalUnit::percent}});
        worker_ = std::jthread([this](std::stop_token stop) {
            std::array<std::uint8_t, 188 * 7> bytes{};
            for (std::size_t at = 0; at < bytes.size(); at += 188) {
                bytes[at] = 0x47;
                bytes[at + 1] = 0x1f;
                bytes[at + 2] = 0xff;
                bytes[at + 3] = 0x10;
            }
            while (!stop.stop_requested()) {
                packets_.publish(bytes);
                std::this_thread::sleep_for(10ms);
            }
        });
        return {};
    }

    void stop() override
    {
        if (worker_.joinable()) {
            worker_.request_stop();
            worker_.join();
            signal_.clear(0);
            packets_.close();
        }
    }
private:
    application::PacketFanOut& packets_;
    application::SignalBoard& signal_;
    std::atomic<unsigned>& starts_;
    std::jthread worker_;
};

class PassFilter final : public application::ServiceFilter {
public:
    void filter(std::span<const std::uint8_t> bytes, std::vector<std::uint8_t>& kept) override
    {
        kept.insert(kept.end(), bytes.begin(), bytes.end());
    }
};

class Factory final : public application::ReceptionFactory {
public:
    explicit Factory(application::SignalBoard& signal) : signal_(signal) {}
    std::unique_ptr<application::MultiplexStream> stream(std::size_t, application::PacketFanOut& packets) override
    {
        return std::make_unique<Reception>(packets, signal_, starts);
    }
    std::unique_ptr<application::ServiceFilter> filter(domain::ServiceId) override { return std::make_unique<PassFilter>(); }
    std::atomic<unsigned> starts{0};
private:
    application::SignalBoard& signal_;
};

struct Rig {
    Rig() : sharing(1, 100ms), factory(signal), streams(lineup, sharing, factory, ids, 128 * 1024),
        frontend(streams, signal, spdlog::default_logger())
    {
        lineup.replace({channel(1, first), channel(2, second)});
    }
    static application::Channel channel(std::uint32_t number, std::shared_ptr<const domain::Multiplex> carrier)
    {
        return {application::NumberedService{application::ScannedService{1, 1, domain::ServiceId(1), std::nullopt, "fixture"}, number}, std::move(carrier)};
    }
    std::shared_ptr<const domain::Multiplex> first = std::make_shared<domain::TerrestrialMultiplex>(
        *domain::Frequency::from_hertz(546'000'000), 8'000'000, *domain::Plp::from(7));
    std::shared_ptr<const domain::Multiplex> second = std::make_shared<domain::CableMultiplex>(*domain::Frequency::from_hertz(682'000'000), 6'900'000);
    application::Lineup lineup;
    application::MultiplexSharing sharing;
    application::SignalBoard signal{1};
    Factory factory;
    delivery::SystemRecordingLeaseIds ids;
    application::TunedChannelStreams streams;
    delivery::SatIpFrontend frontend;
};

} // namespace

TEST_CASE("The SAT>IP server parses exact terrestrial and cable tuning and refuses ambiguous or unsupported requests", "[satip][server]")
{
    using delivery::SatIpTuning;
    CHECK(SatIpTuning::read("freq=546&bw=8&msys=dvbt2&plp=7&pids=0,8191"));
    CHECK(SatIpTuning::read("freq=682.5&sr=6900&msys=dvbc&pids=all"));
    CHECK_FALSE(SatIpTuning::read("freq=546&freq=682&bw=8&msys=dvbt&pids=all"));
    CHECK_FALSE(SatIpTuning::read("freq=546&bw=8&msys=dvbt&plp=1&pids=all"));
    CHECK_FALSE(SatIpTuning::read("freq=546&bw=8&msys=dvbt2&pids=8192"));
    CHECK_FALSE(SatIpTuning::read("freq=546&bw=8&msys=dvbt2&pids=0,0"));
    CHECK_FALSE(SatIpTuning::read("freq=546&bw=8&msys=dvbt2&pids=0,"));
    CHECK_FALSE(SatIpTuning::read("freq=546&bw=8&msys=dvbs&pids=all"));
    CHECK_FALSE(SatIpTuning::read("freq=546&bw=8&msys=dvbt&pids=all&unknown=1"));
    std::array<std::uint8_t, 188> packet{};
    packet[0] = 0x47;
    packet[1] = 0x1f;
    packet[2] = 0xff;
    auto pids = delivery::SatIpPids::read("8191");
    REQUIRE(pids);
    CHECK(pids->keeps(packet));
    packet[2] = 0xfe;
    CHECK_FALSE(pids->keeps(packet));
}

TEST_CASE("The real SAT>IP client shares a reception with a native recording and is refused a different carrier", "[satip][server]")
{
    Rig rig;
    auto recording = rig.streams.take(1);
    REQUIRE(recording);
    auto recorded = rig.streams.open(1, recording->id);
    REQUIRE(recorded);
    const auto port = rig.frontend.start("127.0.0.1", 0);
    REQUIRE(port);
    CHECK_FALSE(rig.frontend.start("127.0.0.1", 0));
    delivery::SatIpFrontend occupied(rig.streams, rig.signal, spdlog::default_logger());
    CHECK_FALSE(occupied.start("127.0.0.1", *port));
    adapters::SatIpSession viewer(std::format("rtsp://127.0.0.1:{}", *port), 0, 3s);
    REQUIRE(viewer.present());
    REQUIRE(viewer.start(*rig.first));
    CHECK(rig.factory.starts == 1);
    const auto reading = viewer.signal();
    REQUIRE(reading);
    CHECK(reading->locked);
    REQUIRE(reading->quality);
    CHECK(reading->quality->value == 80);
    const auto until = std::chrono::steady_clock::now() + 2s;
    std::vector<std::uint8_t> bytes;
    while (bytes.empty() && std::chrono::steady_clock::now() < until) {
        const auto packets = viewer.packets();
        bytes.assign(packets.begin(), packets.end());
    }
    REQUIRE_FALSE(bytes.empty());
    REQUIRE(bytes.size() % 188 == 0);
    CHECK(bytes.front() == 0x47);
    adapters::SatIpSession refused(std::format("rtsp://127.0.0.1:{}", *port), 0, 3s);
    const auto other = refused.start(*rig.second);
    REQUIRE_FALSE(other);
    CHECK(other.error() == application::TunerError::busy);
    viewer.stop();
    REQUIRE(rig.streams.release(recording->id));
    recorded->reset();
    REQUIRE(refused.start(*rig.second));
    CHECK(rig.factory.starts == 2);
    refused.stop();
    rig.frontend.stop();
    CHECK_FALSE(rig.sharing.locked_to(0));
}

TEST_CASE("SAT>IP announcements name the enabled RTSP port and the matching UPnP device", "[satip][server]")
{
    Rig rig;
    class Plan final : public application::CarrierPlan {
    public:
        explicit Plan(const Rig& source) : source_(source) {}
        std::vector<application::CarrierAlternatives> groups() const override
        {
            std::vector<application::CarrierAlternatives> result;
            result.emplace_back(source_.first);
            result.emplace_back(source_.second);
            return result;
        }
    private:
        const Rig& source_;
    } plan(rig);
    const auto device = delivery::SatIpDeviceDescription::make(0x10ab12cd, 8554, plan, 1);
    REQUIRE(device);
    CHECK_FALSE(delivery::SatIpDeviceDescription::make(0x10ab12cd, 8554, plan, 0));
    const auto xml = device->xml();
    CHECK(xml.find("DVBC-1,DVBT2-1") != xml.npos);
    CHECK(xml.find("<satip:X_SATIPRTSPPORT>8554") != xml.npos);
    const auto alive = device->notification("http://192.0.2.1:5004/satip.xml", true);
    CHECK(alive.starts_with("NOTIFY * HTTP/1.1\r\n"));
    CHECK(alive.find("NTS: ssdp:alive\r\n") != alive.npos);
    CHECK(alive.find("LOCATION: http://192.0.2.1:5004/satip.xml") != alive.npos);
    delivery::SatIpDescriptionFrontend description(*device, spdlog::default_logger());
    auto port = description.start("127.0.0.1", 0);
    REQUIRE(port);
    httplib::Client client("127.0.0.1", *port);
    auto response = client.Get("/satip.xml");
    REQUIRE(response);
    CHECK(response->body == xml);
    const auto bye = device->notification("", false);
    CHECK(bye.find("NTS: ssdp:byebye\r\n") != bye.npos);
    CHECK(bye.find("LOCATION:") == bye.npos);
}
