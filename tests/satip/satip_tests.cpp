#include <limits>
#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "adapters/satip/satip_query.hpp"
#include "adapters/satip/satip_session.hpp"
#include "adapters/satip/satip_signal.hpp"
#include "fake_satip.hpp"

using namespace qvn;
using namespace std::chrono_literals;

TEST_CASE("SAT>IP query carries exactly the known carrier fields and never guesses a satellite parameter")
{
    adapters::SatIpQuery query;
    const auto uhf = *domain::Frequency::from_hertz(546'250'000);
    const auto transponder = *domain::Frequency::from_hertz(11'361'750'000);
    CHECK(query.encode(domain::TerrestrialMultiplex(uhf, 8'000'000, *domain::Plp::from(7))) ==
        "freq=546.25&bw=8&msys=dvbt2&plp=7&pids=all");
    CHECK(query.encode(domain::TerrestrialMultiplex(uhf, 1'712'000, std::nullopt, domain::TerrestrialGeneration::second)) ==
        "freq=546.25&bw=1.712&msys=dvbt2&pids=all");
    CHECK(query.encode(domain::CableMultiplex(uhf, 6'900'000)) == "freq=546.25&msys=dvbc&sr=6900&pids=all");
    CHECK(query.encode(domain::SatelliteMultiplex(transponder, domain::Polarisation::vertical, 27'500'000, false)) ==
        "src=1&freq=11361.75&pol=v&msys=dvbs&sr=27500&ro=0.35&mtype=qpsk&plts=off&pids=all");
    CHECK(query.encode(domain::SatelliteMultiplex(transponder, domain::Polarisation::horizontal, 30'000'000, true)) ==
        "src=1&freq=11361.75&pol=h&msys=dvbs2&sr=30000&pids=all");
    CHECK_FALSE(query.encode(domain::TerrestrialMultiplex(uhf, 9'000'000, std::nullopt)));
    CHECK_FALSE(query.encode(domain::CableMultiplex(uhf, 0)));
    CHECK_FALSE(query.encode(domain::AtscMultiplex(uhf)));
}

TEST_CASE("A SAT>IP reception announcement refuses bad framing and invalid signal values")
{
    const adapters::SatIpSignal decoder;
    const std::string text = "ver=1.1;tuner=1,255,1,15,546,8,dvbt2,,,,,,;pids=all";
    std::vector<std::uint8_t> body{0,0,0,static_cast<std::uint8_t>(text.size())};
    body.insert(body.end(), text.begin(), text.end());
    const auto reading = decoder.read(0x53455331u, body);
    REQUIRE(reading);
    CHECK(reading->locked);
    REQUIRE(reading->strength);
    CHECK(reading->strength->value == 255);
    REQUIRE(reading->quality);
    CHECK(reading->quality->value == 100);
    CHECK_FALSE(reading->noise_ratio);
    CHECK_FALSE(decoder.read(0x12345678u, body));
    CHECK_FALSE(decoder.read(0x53455331u, std::span(body).first(3)));
    body[1] = 1;
    CHECK_FALSE(decoder.read(0x53455331u, body));
    body[1] = 0;
    ++body[3];
    CHECK_FALSE(decoder.read(0x53455331u, body));
    --body[3];
    const std::string invalid = "ver=1.1;tuner=1,256,2,16,546";
    std::vector<std::uint8_t> bad{0,0,0,static_cast<std::uint8_t>(invalid.size())};
    bad.insert(bad.end(), invalid.begin(), invalid.end());
    CHECK_FALSE(decoder.read(0x53455331u, bad));
}

TEST_CASE("The real RTSP client follows the loopback SAT>IP stream ID, media lock and teardown", "[satip][wire]")
{
    testing::FakeSatIp server;
    REQUIRE(server.ready());
    adapters::SatIpSession session(server.origin(), 0, 1200ms);
    CHECK(session.present());
    const auto carrier = domain::TerrestrialMultiplex(*domain::Frequency::from_hertz(546'000'000), 8'000'000, *domain::Plp::from(7));
    server.busy(true);
    const auto refused = session.start(carrier);
    REQUIRE_FALSE(refused);
    CHECK(refused.error() == application::TunerError::busy);
    server.busy(false);
    server.locked(false);
    const auto no_lock = session.start(carrier);
    REQUIRE_FALSE(no_lock);
    CHECK(no_lock.error() == application::TunerError::no_signal);
    server.locked(true);
    REQUIRE(session.start(carrier));
    const auto reading = session.signal();
    REQUIRE(reading);
    CHECK(reading->locked);
    REQUIRE(reading->quality);
    CHECK(reading->quality->value == 80);
    const auto until = std::chrono::steady_clock::now() + 2s;
    std::vector<std::uint8_t> bytes;
    while (bytes.empty() && std::chrono::steady_clock::now() < until) {
        const auto packets = session.packets();
        bytes.assign(packets.begin(), packets.end());
    }
    REQUIRE_FALSE(bytes.empty());
    REQUIRE(bytes.size() % 188 == 0);
    for (std::size_t at = 0; at < bytes.size(); at += 188) {
        CHECK(bytes[at] == 0x47);
        CHECK(bytes[at + 1] == 0x1f);
    }
    session.stop();
    const auto requests = server.requests();
    CHECK(std::ranges::any_of(requests, [&](const auto& line) {
        return line == "SETUP " + server.origin() + "/?freq=546&bw=8&msys=dvbt2&plp=7&pids=all RTSP/1.0";
    }));
    CHECK(std::ranges::any_of(requests, [&](const auto& line) {
        return line == "PLAY " + server.origin() + "/stream=7 RTSP/1.0";
    }));
    CHECK(std::ranges::any_of(requests, [&](const auto& line) {
        return line == "TEARDOWN " + server.origin() + "/stream=7 RTSP/1.0";
    }));
}

TEST_CASE("An invalid SAT>IP source and out-of-range local tuner index refuse before opening a session")
{
    const auto carrier = domain::TerrestrialMultiplex(*domain::Frequency::from_hertz(546'000'000), 8'000'000, std::nullopt);
    adapters::SatIpSession invalid("rtsp://127.0.0.1/?unexpected=1", 0, 1ms);
    CHECK_FALSE(invalid.present());
    const auto bad = invalid.start(carrier);
    REQUIRE_FALSE(bad);
    CHECK(bad.error() == application::TunerError::failed);
    testing::FakeSatIp server;
    REQUIRE(server.ready());
    adapters::SatIpSession out_of_range(server.origin(), 1, 1ms);
    CHECK_FALSE(out_of_range.present());
    adapters::SatIpSession extreme(server.origin(), (std::numeric_limits<std::size_t>::max)(), 1ms);
    CHECK_FALSE(extreme.present());
    const auto refused = out_of_range.start(carrier);
    REQUIRE_FALSE(refused);
    CHECK(refused.error() == application::TunerError::failed);
    CHECK_FALSE(extreme.start(carrier));
    CHECK(server.requests().empty());
}
