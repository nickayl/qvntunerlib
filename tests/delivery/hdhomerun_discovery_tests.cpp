#include <cstdint>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "delivery/hdhomerun_discovery.hpp"

using qvn::delivery::HdHomeRunDiscovery;

namespace {

// The request a client broadcasts for any tuner, checksum included.
const std::vector<std::uint8_t> any_tuner{0x00, 0x02, 0x00, 0x0C, 0x01, 0x04, 0xFF, 0xFF, 0xFF, 0xFF,
    0x02, 0x04, 0xFF, 0xFF, 0xFF, 0xFF, 0x73, 0xCC, 0x7D, 0x8F};

const HdHomeRunDiscovery device(0x10AB12CD, 1);

} // namespace

TEST_CASE("The request every client broadcasts is answered", "[delivery][discovery]")
{
    CHECK(device.answers(any_tuner));
}

TEST_CASE("One flipped bit anywhere makes the request a stranger", "[delivery][discovery]")
{
    std::vector<std::size_t> accepted;
    for (std::size_t byte = 0; byte < any_tuner.size(); ++byte) {
        auto damaged = any_tuner;
        damaged[byte] ^= 0x01;
        if (device.answers(damaged)) {
            accepted.push_back(byte);
        }
    }

    CHECK(accepted.empty());
}

TEST_CASE("A request cut short, grown or empty is never answered", "[delivery][discovery]")
{
    for (std::size_t length = 0; length < any_tuner.size(); ++length) {
        const std::vector<std::uint8_t> cut(any_tuner.begin(), any_tuner.begin() + static_cast<std::ptrdiff_t>(length));
        CHECK_FALSE(device.answers(cut));
    }
    auto grown = any_tuner;
    grown.push_back(0x00);
    CHECK_FALSE(device.answers(grown));
}

TEST_CASE("The reply names the device, its tuners and its address, and reads back whole", "[delivery][discovery]")
{
    const auto reply = device.reply("http://192.168.1.20:5004");

    REQUIRE(reply.has_value());
    const std::vector<std::uint8_t> head{0x00, 0x03, 0x00, 0x29, 0x01, 0x04, 0x00, 0x00, 0x00, 0x01, 0x02, 0x04, 0x10, 0xAB, 0x12, 0xCD,
        0x10, 0x01, 0x01, 0x2A, 0x18};
    CHECK(std::vector<std::uint8_t>(reply->begin(), reply->begin() + 21) == head);
    CHECK(std::string(reply->begin() + 21, reply->end() - 4) == "http://192.168.1.20:5004");
    CHECK(reply->size() == 4 + 0x29 + 4);
    // A reply is no request: the device never answers itself.
    CHECK_FALSE(device.answers(*reply));
}

TEST_CASE("An address that is empty, too long or not plain text gives no reply", "[delivery][discovery]")
{
    CHECK_FALSE(device.reply("").has_value());
    CHECK_FALSE(device.reply(std::string(128, 'a')).has_value());
    CHECK(device.reply(std::string(127, 'a')).has_value());
    CHECK_FALSE(device.reply("http://caff\xC3\xA8").has_value());
    CHECK_FALSE(device.reply("http://a b").has_value());
}
#include "../hdhomerun/hdhomerun_wire_fixture.hpp"

TEST_CASE("Discovery rejects malformed known tags and conflicting duplicate identity constraints", "[delivery][discovery]")
{
    const qvn::testing::HdHomeRunWireFixture wire;
    using Bytes = qvn::testing::HdHomeRunWireFixture::Bytes;
    for (const Bytes& fields : {Bytes{0x01, 3, 0, 0, 1}, Bytes{0x01, 4, 0, 0, 0, 1, 0x02, 1, 1},
             Bytes{0x01, 4, 0, 0, 0, 1, 0x02, 4, 0, 0, 0, 1, 0x02, 4, 0xff, 0xff, 0xff, 0xff},
             Bytes{0x01, 4, 0, 0, 0, 5, 0x01, 4, 0, 0, 0, 1}, Bytes{0x02, 4, 0xff, 0xff, 0xff, 0xff},
             Bytes{0x2d, 5, 0, 0, 0, 1, 0}}) {
        CHECK_FALSE(device.answers(wire.frame(2, fields)));
    }
}

TEST_CASE("A discovery multi-type request is answered only when it includes a tuner", "[delivery][discovery]")
{
    const qvn::testing::HdHomeRunWireFixture wire;
    using Bytes = qvn::testing::HdHomeRunWireFixture::Bytes;
    CHECK(device.answers(wire.frame(2, Bytes{0x2d, 8, 0, 0, 0, 5, 0, 0, 0, 1})));
    CHECK_FALSE(device.answers(wire.frame(2, Bytes{0x2d, 8, 0, 0, 0, 5, 0, 0, 0, 6})));
    CHECK_FALSE(device.answers(wire.frame(2, Bytes{0x01, 4, 0, 0, 0, 5, 0x2d, 4, 0, 0, 0, 1})));
}
