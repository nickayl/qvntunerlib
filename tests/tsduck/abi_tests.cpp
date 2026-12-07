#include "adapters/tsduck/tsduck_c.h"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <array>
#include <string>

TEST_CASE("The C ABI rejects invalid arguments and names file errors", "[tsduck][abi]")
{
    CHECK(qvn_td_version() == 1);
    CHECK(qvn_td_tune(nullptr, nullptr) == QVN_TD_FAILED);
    CHECK(qvn_td_tuner_create({nullptr, 1}, 100, 1) == nullptr);
    const char path[] = "qvn-absent-abi-recording.ts";
    auto* tuner = qvn_td_tuner_create({path, sizeof(path) - 1}, 100, 1);
    REQUIRE(tuner != nullptr);
    const qvn_td_carrier invalid{0, 8000000, 0, QVN_TD_TERRESTRIAL, -1, 0, 0};
    CHECK(qvn_td_tune(tuner, &invalid) == QVN_TD_FAILED);
    const qvn_td_carrier valid{474000000, 8000000, 0, QVN_TD_TERRESTRIAL, -1, 0, 0};
    CHECK(qvn_td_tune(tuner, &valid) == QVN_TD_GONE);
    qvn_td_tuner_destroy(tuner);
}

TEST_CASE("Packet decoding crosses the C interface without allocating for the caller", "[tsduck][abi]")
{
    const std::array<uint8_t, 188> garbage{};
    const auto count = [](void* context, const qvn_td_service*) { ++*static_cast<int*>(context); };
    int calls = 0;
    CHECK(qvn_td_services_read(garbage.data(), garbage.size(), &calls, count) == QVN_TD_NO_SIGNAL);
    CHECK(qvn_td_services_read(nullptr, 1, &calls, count) == QVN_TD_FAILED);
    CHECK(qvn_td_services_read(garbage.data(), UINT64_MAX, &calls, count) == QVN_TD_FAILED);
    CHECK(calls == 0);
    auto* filter = qvn_td_filter_create(1);
    REQUIRE(filter);
    const auto packets = [](void* context, const uint8_t*, uint64_t) { ++*static_cast<int*>(context); };
    CHECK(qvn_td_filter_read(filter, garbage.data(), garbage.size(), &calls, packets) == QVN_TD_OK);
    CHECK(calls == 0);
    qvn_td_filter_destroy(filter);
}

namespace {

std::array<uint8_t, 188> eit_packet()
{
    // One EIT p/f section: MJD 40587, 01:02:03 UTC, one hour.
    std::array<uint8_t, 188> packet{};
    packet.fill(0xFF);
    constexpr uint8_t data[] = {
        0x47, 0x40, 0x12, 0x10, 0x00,
        0x4E, 0xF0, 0x24, 0x06, 0x0F, 0xC1, 0, 0,
        0x00, 0xCB, 0x21, 0x7C, 0, 0x4E,
        0x12, 0x34, 0x9E, 0x8B, 0x01, 0x02, 0x03, 0x01, 0, 0, 0x80, 0x09,
        0x4D, 0x07, 'i', 't', 'a', 2, 'T', 'V', 0
    };
    std::copy(std::begin(data), std::end(data), packet.begin());
    uint32_t crc = 0xFFFFFFFF;
    for (std::size_t at = 5; at < sizeof(data); ++at) {
        crc ^= static_cast<uint32_t>(packet[at]) << 24;
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc << 1) ^ ((crc & 0x80000000u) != 0 ? 0x04C11DB7u : 0u);
        }
    }
    for (unsigned at = 0; at < 4; ++at) {
        packet[sizeof(data) + at] = static_cast<uint8_t>(crc >> (24 - at * 8));
    }
    return packet;
}

} // namespace

TEST_CASE("The DLL sends raw UTC events and borrowed UTF-8 through the decoder callback", "[tsduck][abi]")
{
    struct Event {
        uint16_t network{}, transport{}, service{}, id{};
        int64_t starts{}, lasts{};
        std::string title;
        int calls{};
    } received;
    auto* reader = qvn_td_event_reader_create(&received, [](void* raw, const qvn_td_event* event) noexcept {
        auto& out = *static_cast<Event*>(raw);
        try {
            out = {event->network, event->transport, event->service, event->event, event->starts, event->lasts,
                std::string(event->title.data, static_cast<std::size_t>(event->title.size)), out.calls + 1};
        } catch (...) {}
    });
    REQUIRE(reader);
    auto packet = eit_packet();
    CHECK(qvn_td_event_reader_read(reader, packet.data(), packet.size()) == QVN_TD_OK);
    CHECK(received.calls == 1);
    CHECK(received.network == 8572);
    CHECK(received.transport == 203);
    CHECK(received.service == 1551);
    CHECK(received.id == 0x1234);
    CHECK(received.starts == 3723);
    CHECK(received.lasts == 3600);
    CHECK(received.title == "TV");
    packet[3] = 0x11;
    packet[20] ^= 1;
    CHECK(qvn_td_event_reader_read(reader, packet.data(), packet.size()) == QVN_TD_OK);
    CHECK(received.calls == 1);
    qvn_td_event_reader_destroy(reader);
}
