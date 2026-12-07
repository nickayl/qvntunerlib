#include <array>
#include <atomic>
#include <chrono>
#include <format>
#include <limits>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <spdlog/sinks/ostream_sink.h>
#include <thread>

#include <catch2/catch_test_macros.hpp>
#include <spdlog/spdlog.h>

#include "adapters/satip/satip_session.hpp"
#include "adapters/satip/satip_signal.hpp"
#include "adapters/satip/satip_status.hpp"
#include "application/tuned_channel_streams.hpp"
#include "delivery/satip_announcement.hpp"
#include "delivery/satip_description_frontend.hpp"
#include "delivery/satip_frontend.hpp"
#include "delivery/satip_tuning.hpp"
#include "delivery/satip_transport.hpp"
#include "delivery/satip_reception_report.hpp"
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

/// @brief Exchanges bounded RTSP requests with the test listener.
class RawControl final {
public:
    explicit RawControl(std::uint16_t port)
    {
        socket_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        const auto address = delivery::UdpSocket::address("127.0.0.1", port);
        if (socket_ == INVALID_SOCKET || !address || ::connect(socket_, reinterpret_cast<const sockaddr*>(&*address), sizeof(*address)) != 0) {
            close();
            throw std::runtime_error("RTSP fixture could not connect");
        }
    }
    ~RawControl() { close(); }
    RawControl(const RawControl&) = delete;
    RawControl& operator=(const RawControl&) = delete;

    void close() noexcept
    {
        if (socket_ != INVALID_SOCKET) {
            httplib::detail::close_socket(socket_);
            socket_ = INVALID_SOCKET;
        }
    }

    std::string exchange(std::string_view request)
    {
        while (!request.empty()) {
            const auto sent = httplib::detail::send_socket(socket_, request.data(), request.size(), CPPHTTPLIB_SEND_FLAGS);
            if (sent <= 0) { throw std::runtime_error("RTSP fixture could not send"); }
            request.remove_prefix(static_cast<std::size_t>(sent));
        }
        std::string answer;
        std::array<char, 2048> buffer{};
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (std::chrono::steady_clock::now() < deadline && answer.size() < 8192) {
            if (httplib::detail::select_read(socket_, 0, 20'000) <= 0) { continue; }
            const auto received = ::recv(socket_, buffer.data(), static_cast<int>(buffer.size()), 0);
            if (received <= 0) { break; }
            answer.append(buffer.data(), static_cast<std::size_t>(received));
            if (answer.find("\r\n\r\n") != answer.npos) { return answer; }
        }
        throw std::runtime_error("RTSP fixture did not receive a complete response");
    }

private:
    delivery::UdpSocket winsock_;
    socket_t socket_ = INVALID_SOCKET;
};

/// @brief Reserves one adjacent even/odd UDP receiver pair.
struct RtpPorts {
    RtpPorts()
    {
        for (unsigned attempt = 0; attempt < 32; ++attempt) {
            rtp = std::make_unique<delivery::UdpSocket>();
            rtcp = std::make_unique<delivery::UdpSocket>();
            const auto candidate = rtp->bind("127.0.0.1", 0);
            if (candidate && *candidate % 2 == 0 && *candidate < 65535 &&
                rtcp->bind("127.0.0.1", static_cast<std::uint16_t>(*candidate + 1))) {
                port = *candidate;
                return;
            }
        }
        throw std::runtime_error("No UDP port pair available for RTSP fixture");
    }
    std::unique_ptr<delivery::UdpSocket> rtp;
    std::unique_ptr<delivery::UdpSocket> rtcp;
    std::uint16_t port = 0;
};

std::string setup_request(std::uint16_t port, std::string_view transport)
{
    return std::format("SETUP rtsp://127.0.0.1:{}/?freq=546&bw=8&msys=dvbt2&plp=7&pids=all RTSP/1.0\r\nCSeq: 1\r\nTransport: {}\r\n\r\n",
        port, transport);
}

std::string header(std::string_view response, std::string_view name)
{
    const auto marker = std::format("\r\n{}: ", name);
    const auto start = response.find(marker);
    if (start == response.npos) { throw std::runtime_error("Required RTSP header absent"); }
    auto value = response.substr(start + marker.size());
    value = value.substr(0, value.find_first_of(";\r\n"));
    return std::string(value);
}

std::string keepalive(std::uint16_t port, std::string_view session, unsigned sequence)
{
    return std::format("OPTIONS rtsp://127.0.0.1:{}/ RTSP/1.0\r\nCSeq: {}\r\nSession: {}\r\n\r\n", port, sequence, session);
}

std::string valid_transport(std::uint16_t port)
{
    return std::format("RTP/AVP;unicast;client_port={}-{}", port, static_cast<unsigned>(port) + 1);
}

bool wait_free(Rig& rig, std::chrono::milliseconds maximum)
{
    const auto until = std::chrono::steady_clock::now() + maximum;
    while (rig.sharing.locked_to(0) && std::chrono::steady_clock::now() < until) {
        std::this_thread::sleep_for(10ms);
    }
    return !rig.sharing.locked_to(0);
}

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

TEST_CASE("An absent signal emits the exact terrestrial SES1 packet and cable uses its own field order", "[satip][server]")
{
    const auto terrestrial = delivery::SatIpTuning::read("freq=546.0&bw=8&msys=dvbt2&plp=7&pids=0,8191");
    REQUIRE(terrestrial);
    const auto cable = delivery::SatIpTuning::read("freq=682.5&sr=6900&msys=dvbc&pids=all");
    REQUIRE(cable);
    const auto expected = [](std::string_view text) {
        std::vector<std::uint8_t> bytes{0x80, 0xcc, 0, 0x11, 1, 2, 3, 4, 'S', 'E', 'S', '1', 0, 0, 0, 55};
        bytes.insert(bytes.end(), text.begin(), text.end());
        bytes.push_back(0);
        return bytes;
    };
    const auto missing = delivery::SatIpReceptionReport().packet(0, std::nullopt, 0x01020304, terrestrial->report);
    CHECK(missing == expected("ver=1.1;tuner=1,0,0,0,546.0,8,dvbt2,,,,,7,,;pids=0,8191"));
    const auto reading = adapters::SatIpSignal().read(0x53455331u, std::span(missing).subspan(12));
    REQUIRE(reading);
    CHECK_FALSE(reading->locked);
    REQUIRE(reading->strength);
    CHECK(reading->strength->value == 0);
    REQUIRE(reading->quality);
    CHECK(reading->quality->value == 0);
    const application::SignalReading locked{true, application::SignalMeasure{200, application::SignalUnit::counter},
        std::nullopt, application::SignalMeasure{80, application::SignalUnit::percent}};
    CHECK(delivery::SatIpReceptionReport().packet(0, locked, 0x01020304, cable->report) ==
        expected("ver=1.2;tuner=1,200,1,12,682.5,,dvbc,,6900,,,,;pids=all"));
}

TEST_CASE("The PID boundary accepts 32 distinct entries, all and none, but not 33", "[satip][server]")
{
    std::string list;
    for (auto pid : std::views::iota(0, 32)) {
        if (!list.empty()) { list += ','; }
        list += std::to_string(pid);
    }
    CHECK(delivery::SatIpPids::read(list));
    CHECK_FALSE(delivery::SatIpPids::read(list + ",32"));
    CHECK(delivery::SatIpPids::read("8191,0,7"));
    CHECK_FALSE(delivery::SatIpPids::read("7,0,7"));
    CHECK_FALSE(delivery::SatIpPids::read("8192"));
    std::array<std::uint8_t, 188> packet{};
    packet[0] = 0x47; packet[1] = 0x1f; packet[2] = 0xff;
    const auto all = delivery::SatIpPids::read("all");
    const auto none = delivery::SatIpPids::read("none");
    REQUIRE(all);
    REQUIRE(none);
    CHECK(all->keeps(packet));
    CHECK_FALSE(none->keeps(packet));
}

TEST_CASE("Malformed unicast Transport is refused before the tuner and a valid client follows", "[satip][server]")
{
    using delivery::SatIpTransport;
    CHECK(SatIpTransport::read("Transport: RTP/AVP;unicast;client_port=65534-65535\r\n\r\n"));
    for (const std::string_view bad : {
        "Transport: RTP/AVP;unicast;client_port=0-1\r\n\r\n",
        "Transport: RTP/AVP;unicast;client_port=1235-1236\r\n\r\n",
        "Transport: RTP/AVP;unicast;client_port=1234-1236\r\n\r\n",
        "Transport: RTP/AVP;unicast;client_port=999999-999999\r\n\r\n",
        "Transport: RTP/AVP;multicast;client_port=1234-1235\r\n\r\n",
        "Transport: RTP/AVP;unicast;client_port=1234-1235;destination=127.0.0.1\r\n\r\n",
        "Transport: RTP/AVP;unicast;client_port=1234-1235\r\nTransport: RTP/AVP;unicast;client_port=1234-1235\r\n\r\n"}) {
        CHECK_FALSE(SatIpTransport::read(bad));
    }
    Rig rig;
    const auto port = rig.frontend.start("127.0.0.1", 0);
    REQUIRE(port);
    RawControl raw(*port);
    const auto rejected = raw.exchange(setup_request(*port, "RTP/AVP;unicast;client_port=999999-999999"));
    CHECK(rejected.starts_with("RTSP/1.0 461"));
    CHECK_FALSE(rig.sharing.locked_to(0));
    CHECK(rig.factory.starts == 0);
    adapters::SatIpSession valid(std::format("rtsp://127.0.0.1:{}", *port), 0, 3s);
    REQUIRE(valid.start(*rig.first));
    valid.stop();
    CHECK(wait_free(rig, 1s));
}

TEST_CASE("A recording preempts a SAT>IP RTP viewer and the ended session refuses keepalive", "[satip][server]")
{
    Rig rig;
    const auto port = rig.frontend.start("127.0.0.1", 0);
    REQUIRE(port);
    RtpPorts receivers;
    RawControl raw(*port);
    const auto setup = raw.exchange(setup_request(*port, valid_transport(receivers.port)));
    REQUIRE(setup.starts_with("RTSP/1.0 200"));
    const auto session = header(setup, "Session");
    const auto stream = header(setup, "com.ses.streamID");
    REQUIRE(raw.exchange(std::format("PLAY rtsp://127.0.0.1:{}/stream={} RTSP/1.0\r\nCSeq: 2\r\nSession: {}\r\n\r\n",
        *port, stream, session)).starts_with("RTSP/1.0 200"));
    sockaddr_in sender{};
    const auto rtp = receivers.rtp->receive(1500, sender);
    REQUIRE(rtp);
    REQUIRE(rtp->size() >= 12 + 188);
    CHECK((*rtp)[12] == 0x47);
    auto claim = rig.streams.take(2);
    REQUIRE(claim);
    auto recording = rig.streams.open(2, claim->id);
    REQUIRE(recording);
    const auto until = std::chrono::steady_clock::now() + 2s;
    unsigned sequence = 3;
    std::string response;
    do {
        response = raw.exchange(keepalive(*port, session, sequence++));
        if (response.starts_with("RTSP/1.0 454")) { break; }
        std::this_thread::sleep_for(20ms);
    } while (std::chrono::steady_clock::now() < until);
    CHECK(response.starts_with("RTSP/1.0 454"));
    const auto drained = std::chrono::steady_clock::now() + 1s;
    while (std::chrono::steady_clock::now() < drained && receivers.rtp->receive(50, sender)) {}
    CHECK_FALSE(receivers.rtp->receive(100, sender));
    const auto packets = (*recording)->read(500ms);
    REQUIRE(packets);
    CHECK_FALSE(packets->empty());
    CHECK(packets->front() == 0x47);
    REQUIRE(rig.streams.release(claim->id));
}

#if !defined(_WIN32) || defined(_MSC_VER)
TEST_CASE("RTSP sessions survive control disconnect and OPTIONS refreshes their reclaim window", "[satip][server]")
{
    Rig rig;
    delivery::SatIpFrontend short_lived(rig.streams, rig.signal, spdlog::default_logger(), {.reclamation = 1s});
    const auto port = short_lived.start("127.0.0.1", 0);
    REQUIRE(port);
    RtpPorts receivers;
    {
        RawControl control(*port);
        REQUIRE(control.exchange(setup_request(*port, valid_transport(receivers.port))).starts_with("RTSP/1.0 200"));
    }
    CHECK(rig.sharing.locked_to(0));
    CHECK(wait_free(rig, 2s));
    std::string session;
    const auto started = std::chrono::steady_clock::now();
    {
        RawControl control(*port);
        const auto setup = control.exchange(setup_request(*port, valid_transport(receivers.port)));
        REQUIRE(setup.starts_with("RTSP/1.0 200"));
        session = header(setup, "Session");
    }
    std::this_thread::sleep_until(started + 600ms);
    {
        RawControl reconnect(*port);
        REQUIRE(reconnect.exchange(keepalive(*port, session, 2)).starts_with("RTSP/1.0 200"));
    }
    std::this_thread::sleep_until(started + 1200ms);
    CHECK(rig.sharing.locked_to(0));
    CHECK(wait_free(rig, 2s));
}
#endif

TEST_CASE("An internal viewer factory exception is forwarded once without its text", "[satip][server]")
{
    class ThrowingViewer final : public application::MultiplexStreams {
        std::expected<application::MultiplexView, application::ChannelOpenError> open_multiplex(const domain::Multiplex&) override
        {
            throw std::runtime_error("fixture confidential diagnostic");
        }
    } streams;
    application::SignalBoard signal(1);
    std::ostringstream messages;
    const auto logger = std::make_shared<spdlog::logger>("fixture", std::make_shared<spdlog::sinks::ostream_sink_mt>(messages));
    logger->set_pattern("%l %v");
    delivery::SatIpFrontend frontend(streams, signal, logger);
    const auto port = frontend.start("127.0.0.1", 0);
    REQUIRE(port);
    const auto carrier = domain::TerrestrialMultiplex(*domain::Frequency::from_hertz(546'000'000), 8'000'000, std::nullopt);
    adapters::SatIpSession viewer(std::format("rtsp://127.0.0.1:{}", *port), 0, 1s);
    CHECK_FALSE(viewer.start(carrier));
    frontend.stop();
    const auto log = messages.str();
#if defined(_WIN32) && !defined(_MSC_VER)
    const std::string_view expected = "error SAT>IP bridge internal failure:";
#else
    const std::string_view expected = "error SAT>IP viewer creation failed.";
#endif
    const auto first = log.find(expected);
    REQUIRE(first != log.npos);
    CHECK(log.find(expected, first + expected.size()) == log.npos);
    CHECK(log.find("fixture confidential diagnostic") == log.npos);
}

TEST_CASE("Unknown extreme SAT>IP wire statuses are refused before enum conversion", "[satip][server]")
{
    std::ostringstream messages;
    spdlog::logger logger("fixture", std::make_shared<spdlog::sinks::ostream_sink_mt>(messages));
    logger.set_pattern("%v");
    const auto smallest = (std::numeric_limits<std::int32_t>::min)();
    const auto largest = (std::numeric_limits<std::int32_t>::max)();
    CHECK(adapters::SatIpStatus().tuner(smallest, &logger) == application::TunerError::failed);
    CHECK(adapters::SatIpStatus().tuner(largest, &logger) == application::TunerError::failed);
    CHECK(adapters::SatIpStatus().channel(smallest) == application::ChannelOpenError::failed);
    CHECK(adapters::SatIpStatus().stream(largest) == application::StreamEnd::source_ended);
    const auto log = messages.str();
    const auto first = log.find("Unknown SAT>IP ABI status");
    REQUIRE(first != log.npos);
    CHECK(log.find("Unknown SAT>IP ABI status", first + 1) == log.npos);
}
