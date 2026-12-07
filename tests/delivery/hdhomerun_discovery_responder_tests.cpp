#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <spdlog/sinks/ostream_sink.h>

#include "delivery/hdhomerun_discovery_responder.hpp"
#include "delivery/udp_socket.hpp"
#include "refusal.hpp"

using namespace qvn::delivery;
using Catch::Matchers::ContainsSubstring;

namespace {

// The request a client broadcasts for any tuner, checksum included.
const std::vector<std::uint8_t> any_tuner{0x00, 0x02, 0x00, 0x0C, 0x01, 0x04, 0xFF, 0xFF, 0xFF, 0xFF,
    0x02, 0x04, 0xFF, 0xFF, 0xFF, 0xFF, 0x73, 0xCC, 0x7D, 0x8F};

struct Rig {
    Rig() { logger->set_level(spdlog::level::trace); }

    /// @brief Sends a discovery request and waits for its response.
    /// @param port The responder port.
    /// @param datagram The test request.
    /// @param wait The response deadline in milliseconds.
    /// @return The received datagram, or none at the deadline.
    std::optional<std::vector<std::uint8_t>> ask(std::uint16_t port, const std::vector<std::uint8_t>& datagram, int wait = 3000)
    {
        sockaddr_in from{};
        client.send(datagram, UdpSocket::address("127.0.0.1", port).value());
        return client.receive(wait, from);
    }

    std::ostringstream written;
    std::shared_ptr<spdlog::logger> logger =
        std::make_shared<spdlog::logger>("test", std::make_shared<spdlog::sinks::ostream_sink_mt>(written));
    HdHomeRunDiscovery codec{0x10AB12CD, 2};
    HdHomeRunDiscoveryResponder responder{codec, 5004, logger};
    UdpSocket client;
};

} // namespace

TEST_CASE("A client that asks for any tuner is told where the device is", "[delivery][discovery][socket]")
{
    Rig rig;
    REQUIRE(rig.client.bind("127.0.0.1", 0).has_value());
    const auto port = rig.responder.start("127.0.0.1", 0);
    REQUIRE(port.has_value());

    const auto reply = rig.ask(*port, any_tuner);

    REQUIRE(reply.has_value());
    CHECK(*reply == rig.codec.reply("http://127.0.0.1:5004").value());
}

TEST_CASE("A stranger's datagram gets no reply, and the next request is still answered", "[delivery][discovery][socket]")
{
    Rig rig;
    REQUIRE(rig.client.bind("127.0.0.1", 0).has_value());
    const auto port = rig.responder.start("127.0.0.1", 0).value();
    auto flipped = any_tuner;
    flipped[5] ^= 0x01;

    CHECK_FALSE(rig.ask(port, flipped, 300).has_value());
    CHECK_FALSE(rig.ask(port, {}, 300).has_value());
    CHECK_FALSE(rig.ask(port, std::vector<std::uint8_t>(2048, 0xFF), 300).has_value());
    CHECK_FALSE(rig.ask(port, rig.codec.reply("http://127.0.0.1:5004").value(), 300).has_value());

    CHECK(rig.ask(port, any_tuner).has_value());
}

TEST_CASE("A discovery port that is taken is reported, and a malformed address binds nothing", "[delivery][discovery][socket]")
{
    Rig rig;
    const auto port = rig.responder.start("127.0.0.1", 0).value();
    HdHomeRunDiscoveryResponder second{rig.codec, 5004, rig.logger};
    HdHomeRunDiscoveryResponder third{rig.codec, 5004, rig.logger};

    CHECK(refusal_of(second.start("127.0.0.1", port)) == FrontendError::bind_failed);
    CHECK(refusal_of(third.start("not an address", 0)) == FrontendError::bind_failed);
    CHECK(refusal_of(rig.responder.start("127.0.0.1", 0)) == FrontendError::already_started);
    CHECK_THAT(rig.written.str(), ContainsSubstring("could not bind"));
}

TEST_CASE("A stopped responder gives its port back and can start again", "[delivery][discovery][socket]")
{
    Rig rig;
    REQUIRE(rig.client.bind("127.0.0.1", 0).has_value());
    const auto port = rig.responder.start("127.0.0.1", 0).value();

    rig.responder.stop();
    rig.responder.stop();

    CHECK_FALSE(rig.ask(port, any_tuner, 300).has_value());
    const auto again = rig.responder.start("127.0.0.1", port);
    REQUIRE(again.has_value());
    CHECK(rig.ask(*again, any_tuner).has_value());
}
TEST_CASE("An oversized UDP discovery datagram is discarded whole and the next one is received", "[delivery][discovery][socket]")
{
    UdpSocket reader;
    UdpSocket writer;
    const auto port = reader.bind("127.0.0.1", 0);
    REQUIRE(port);
    const auto destination = UdpSocket::address("127.0.0.1", *port);
    REQUIRE(destination);
    REQUIRE(writer.send(std::vector<std::uint8_t>(2049, 0), *destination));
    sockaddr_in sender{};
    CHECK_FALSE(reader.receive(1000, sender));
    REQUIRE(writer.send(any_tuner, *destination));
    const auto received = reader.receive(1000, sender);
    REQUIRE(received);
    CHECK(*received == any_tuner);
}
