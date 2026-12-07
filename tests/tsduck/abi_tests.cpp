#include "adapters/tsduck/tsduck_c.h"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <functional>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

TEST_CASE("The C ABI rejects invalid arguments and names file errors", "[tsduck][abi]")
{
    CHECK(qvn_td_version() == 2);
    CHECK(qvn_td_minor_version() >= 1);
    CHECK(qvn_td_tune(nullptr, nullptr) == QVN_TD_FAILED);
    CHECK(qvn_td_tuner_create({nullptr, 1}, 100, 1) == nullptr);
    const char path[] = "qvn-absent-abi-recording.ts";
    auto* tuner = qvn_td_tuner_create({path, sizeof(path) - 1}, 100, 1);
    REQUIRE(tuner != nullptr);
    const qvn_td_carrier invalid{0, 8000000, 0, QVN_TD_TERRESTRIAL, -1, 0, 0};
    CHECK(qvn_td_tune(tuner, &invalid) == QVN_TD_INVALID_REQUEST);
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
    CHECK(qvn_td_services_read(nullptr, 1, &calls, count) == QVN_TD_INVALID_REQUEST);
    CHECK(qvn_td_services_read(garbage.data(), UINT64_MAX, &calls, count) == QVN_TD_INVALID_REQUEST);
    CHECK(calls == 0);
    auto* filter = qvn_td_filter_create(1);
    REQUIRE(filter);
    const auto packets = [](void* context, const uint8_t*, uint64_t) { ++*static_cast<int*>(context); };
    CHECK(qvn_td_filter_read(filter, garbage.data(), garbage.size(), &calls, packets) == QVN_TD_OK);
    CHECK(calls == 0);
    qvn_td_filter_destroy(filter);
}

namespace {

std::array<uint8_t, 188> announced_event(uint16_t service, std::vector<uint8_t> title, uint8_t continuity);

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
    auto packet = announced_event(1551, {'T', 'V'}, 0);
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

TEST_CASE("C ABI validation refuses null arguments, oversized text and partial packets on every entry", "[tsduck][abi]")
{
    const uint8_t bytes[188]{};
    const char path[] = "qvn-absent-abi-recording.ts";
    const qvn_td_text source{path, sizeof(path) - 1};
    const auto svc = [](void*, const qvn_td_service*) noexcept {};
    const auto event = [](void*, const qvn_td_event*) noexcept {};
    const auto packet = [](void*, const uint8_t*, uint64_t) noexcept {};
    const auto signal = [](void*, const qvn_td_signal*) noexcept {};
    const auto ended = [](void*) noexcept {};
    const auto device = [](void*, qvn_td_text, qvn_td_text, const qvn_td_text*, uint64_t, int32_t, int32_t) noexcept {};
    CHECK(qvn_td_tuner_create({path, 1024u * 1024u + 1}, 100, 1) == nullptr);
    CHECK(qvn_td_tuner_create(source, 100, 2) == nullptr);
    CHECK(qvn_td_services(nullptr, nullptr, svc) == QVN_TD_FAILED);
    CHECK(qvn_td_inventory(1, nullptr, nullptr) == QVN_TD_INVALID_REQUEST);
    CHECK(qvn_td_inventory(2, nullptr, device) == QVN_TD_INVALID_REQUEST);
    CHECK(qvn_td_stream_create({nullptr, 1}, 100, 1, nullptr, packet, event, signal, ended) == nullptr);
    CHECK(qvn_td_stream_create(source, 100, 2, nullptr, packet, event, signal, ended) == nullptr);
    CHECK(qvn_td_stream_create(source, 100, 1, nullptr, nullptr, event, signal, ended) == nullptr);
    CHECK(qvn_td_stream_create(source, 100, 1, nullptr, packet, nullptr, signal, ended) == nullptr);
    CHECK(qvn_td_stream_create(source, 100, 1, nullptr, packet, event, nullptr, ended) == nullptr);
    CHECK(qvn_td_stream_create(source, 100, 1, nullptr, packet, event, signal, nullptr) == nullptr);
    CHECK(qvn_td_stream_start(nullptr, nullptr) == QVN_TD_FAILED);
    CHECK(qvn_td_event_reader_create(nullptr, nullptr) == nullptr);
    CHECK(qvn_td_event_reader_read(nullptr, bytes, sizeof(bytes)) == QVN_TD_FAILED);
    CHECK(qvn_td_filter_read(nullptr, bytes, sizeof(bytes), nullptr, packet) == QVN_TD_FAILED);
    CHECK(qvn_td_services_read(bytes, sizeof(bytes), nullptr, nullptr) == QVN_TD_INVALID_REQUEST);
    CHECK(qvn_td_services_read(bytes, sizeof(bytes) - 1, nullptr, svc) == QVN_TD_INVALID_REQUEST);
    CHECK(qvn_td_services_read(bytes, 128u * 1024u * 1024u + 188, nullptr, svc) == QVN_TD_INVALID_REQUEST);

    auto* tuner = qvn_td_tuner_create(source, 100, 1);
    REQUIRE(tuner);
    CHECK(qvn_td_services(tuner, nullptr, nullptr) == QVN_TD_INVALID_REQUEST);
    const qvn_td_carrier impossible{474000000, 8000000, 0, QVN_TD_TERRESTRIAL, 256, 0, 0};
    CHECK(qvn_td_tune(tuner, &impossible) == QVN_TD_INVALID_REQUEST);
    CHECK(qvn_td_last_failure(tuner).size != 0);
    qvn_td_tuner_destroy(tuner);

    auto* stream = qvn_td_stream_create(source, 100, 1, nullptr, packet, event, signal, ended);
    REQUIRE(stream);
    CHECK(qvn_td_stream_start(stream, nullptr) == QVN_TD_INVALID_REQUEST);
    qvn_td_stream_destroy(stream);

    auto* filter = qvn_td_filter_create(1);
    REQUIRE(filter);
    CHECK(qvn_td_filter_read(filter, bytes, sizeof(bytes), nullptr, nullptr) == QVN_TD_INVALID_REQUEST);
    CHECK(qvn_td_filter_read(filter, nullptr, 188, nullptr, packet) == QVN_TD_INVALID_REQUEST);
    CHECK(qvn_td_filter_read(filter, bytes, 187, nullptr, packet) == QVN_TD_INVALID_REQUEST);
    CHECK(qvn_td_filter_read(filter, bytes, 128u * 1024u * 1024u + 188, nullptr, packet) == QVN_TD_INVALID_REQUEST);
    qvn_td_filter_destroy(filter);

    auto* reader = qvn_td_event_reader_create(nullptr, event);
    REQUIRE(reader);
    CHECK(qvn_td_event_reader_read(reader, nullptr, 188) == QVN_TD_INVALID_REQUEST);
    CHECK(qvn_td_event_reader_read(reader, bytes, 187) == QVN_TD_INVALID_REQUEST);
    CHECK(qvn_td_event_reader_read(reader, bytes, 128u * 1024u * 1024u + 188) == QVN_TD_INVALID_REQUEST);
    qvn_td_event_reader_destroy(reader);
}

TEST_CASE("Stopping or destroying a stream waits for the callback to return", "[tsduck][abi]")
{
    using namespace std::chrono_literals;
    const auto path = std::filesystem::temp_directory_path() /
        ("qvn-abi-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".ts");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove(path, error); }
    } cleanup{path};
    {
        std::array<uint8_t, 376> bytes{};
        bytes[0] = bytes[188] = 0x47;
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        REQUIRE(file.good());
    }

    const auto utf8 = path.u8string();
    const std::string source(utf8.begin(), utf8.end());
    const qvn_td_carrier carrier{474000000, 8000000, 0, QVN_TD_TERRESTRIAL, -1, 0, 0};
    for (const bool destroy : {false, true}) {
        struct Gate {
            std::promise<void> entered;
            std::shared_future<void> release;
            std::atomic<int> ended{0};
            std::atomic<bool> first{true};
        };
        std::promise<void> release;
        Gate gate{std::promise<void>{}, release.get_future().share()};
        auto entered = gate.entered.get_future();
        auto* stream = qvn_td_stream_create({source.data(), source.size()}, 100, 1, &gate,
            [](void* context, const uint8_t*, uint64_t) noexcept {
                auto& held = *static_cast<Gate*>(context);
                if (held.first.exchange(false)) {
                    held.entered.set_value();
                    held.release.wait();
                }
            }, [](void*, const qvn_td_event*) noexcept {}, [](void*, const qvn_td_signal*) noexcept {},
            [](void* context) noexcept { ++static_cast<Gate*>(context)->ended; });
        REQUIRE(stream);
        REQUIRE(qvn_td_stream_start(stream, &carrier) == QVN_TD_OK);
        const auto entered_status = entered.wait_for(2s);
        auto stopping = std::async(std::launch::async, [=] {
            if (destroy) { qvn_td_stream_destroy(stream); }
            else { qvn_td_stream_stop(stream); }
        });
        const auto before_release = stopping.wait_for(50ms);
        release.set_value();
        stopping.get();
        CHECK(entered_status == std::future_status::ready);
        CHECK(before_release == std::future_status::timeout);
        CHECK(gate.ended.load() == 1);
        if (!destroy) { qvn_td_stream_destroy(stream); }
    }
}

namespace {

std::array<uint8_t, 188> raw_section(uint16_t pid, std::vector<uint8_t> section, uint8_t continuity = 0)
{
    const auto length = section.size() + 1;
    section[1] = static_cast<uint8_t>((section[0] == 0 ? 0xB0 : 0xF0) | (length >> 8));
    section[2] = static_cast<uint8_t>(length);
    uint32_t crc = 0xFFFFFFFF;
    for (const uint8_t byte : section) {
        crc ^= static_cast<uint32_t>(byte) << 24;
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc << 1) ^ ((crc & 0x80000000u) != 0 ? 0x04C11DB7u : 0u);
        }
    }
    for (unsigned at = 0; at < 4; ++at) { section.push_back(static_cast<uint8_t>(crc >> (24 - at * 8))); }
    std::array<uint8_t, 188> result{};
    result.fill(0xFF);
    result[0] = 0x47;
    result[1] = static_cast<uint8_t>(0x40 | (pid >> 8));
    result[2] = static_cast<uint8_t>(pid);
    result[3] = static_cast<uint8_t>(0x10 | continuity);
    result[4] = 0;
    std::copy(section.begin(), section.end(), result.begin() + 5);
    return result;
}

std::array<uint8_t, 188> described_service(std::vector<uint8_t> name)
{
    const auto size = static_cast<uint8_t>(name.size());
    std::vector<uint8_t> section{0x42, 0, 0, 0, 0xCB, 0xC1, 0, 0,
        0x21, 0x7C, 0xFF, 0x06, 0x0F, 0xFF, 0x80, static_cast<uint8_t>(6 + size),
        0x48, static_cast<uint8_t>(4 + size), 1, 1, 'P', size};
    section.insert(section.end(), name.begin(), name.end());
    return raw_section(0x11, std::move(section));
}

std::array<uint8_t, 188> announced_event(uint16_t service, std::vector<uint8_t> title, uint8_t continuity)
{
    const auto size = static_cast<uint8_t>(title.size());
    std::vector<uint8_t> section{0x4E, 0, 0, static_cast<uint8_t>(service >> 8), static_cast<uint8_t>(service),
        0xC1, 0, 0, 0, 0xCB, 0x21, 0x7C, 0, 0x4E, 0x12, 0x34, 0x9E, 0x8B,
        0x01, 0x02, 0x03, 0x01, 0, 0, 0x80, static_cast<uint8_t>(7 + size),
        0x4D, static_cast<uint8_t>(5 + size), 'i', 't', 'a', size};
    section.insert(section.end(), title.begin(), title.end());
    section.push_back(0);
    return raw_section(0x12, std::move(section), continuity);
}

} // namespace

TEST_CASE("Service decoding refuses corrupt and incomplete sections and preserves broadcast accents", "[tsduck][abi]")
{
    std::vector<std::string> names;
    const auto service = [](void* context, const qvn_td_service* value) noexcept {
        try {
            static_cast<std::vector<std::string>*>(context)->emplace_back(value->name.data,
                static_cast<std::size_t>(value->name.size));
        } catch (...) {}
    };
    const auto valid = described_service({'C', 'i', 't', 't', 0xC1, 'a'});
    auto corrupt = valid;
    corrupt[20] ^= 1;
    CHECK(qvn_td_services_read(corrupt.data(), corrupt.size(), &names, service) == QVN_TD_NO_SIGNAL);
    auto incomplete = valid;
    incomplete[6] = 0xF1;
    incomplete[7] = 0x80;
    CHECK(qvn_td_services_read(incomplete.data(), incomplete.size(), &names, service) == QVN_TD_NO_SIGNAL);
    CHECK(names.empty());
    CHECK(qvn_td_services_read(valid.data(), valid.size(), &names, service) == QVN_TD_OK);
    REQUIRE(names.size() == 1);
    CHECK(names[0] == "Citt\xC3\xA0");
}

TEST_CASE("An invalid encoded title does not discard a following event", "[tsduck][abi]")
{
    std::vector<std::string> titles;
    const auto callback = [](void* context, const qvn_td_event* event) noexcept {
        try {
            static_cast<std::vector<std::string>*>(context)->emplace_back(event->title.data,
                static_cast<std::size_t>(event->title.size));
        } catch (...) {}
    };
    auto* reader = qvn_td_event_reader_create(&titles, callback);
    REQUIRE(reader);
    const auto accented = announced_event(1, {'C', 0xC1, 'e'}, 0);
    const auto invalid = announced_event(2, {0x15, 'a', 0xC3, 0x28, 0xFF, 'b', 0xE2, 0x82}, 1);
    auto incomplete = announced_event(3, {'x'}, 2);
    incomplete[6] = 0xF1;
    incomplete[7] = 0x80;
    const auto after = announced_event(4, {'D','o','p','o'}, 3);
    for (const auto& packet : {accented, invalid, incomplete, after}) {
        CHECK(qvn_td_event_reader_read(reader, packet.data(), packet.size()) == QVN_TD_OK);
    }
    qvn_td_event_reader_destroy(reader);
    REQUIRE(titles.size() == 3);
    CHECK(titles[0] == "C\xC3\xA8");
    CHECK(titles[1].find('a') != std::string::npos);
    CHECK(titles[2] == "Dopo");
}

TEST_CASE("A filter for a missing service emits no packets from a valid programme table", "[tsduck][abi]")
{
    const auto pat = raw_section(0, {0, 0, 0, 0, 0xCB, 0xC1, 0, 0, 0x06, 0x0F, 0xE1, 0x00});
    auto* filter = qvn_td_filter_create(1552);
    REQUIRE(filter);
    int calls = 0;
    CHECK(qvn_td_filter_read(filter, pat.data(), pat.size(), &calls,
        [](void* context, const uint8_t*, uint64_t) noexcept { ++*static_cast<int*>(context); }) == QVN_TD_OK);
    CHECK(calls == 0);
    qvn_td_filter_destroy(filter);
}

TEST_CASE("ABI v2 validates discovery handles and does not invent carrier information for a recording", "[tsduck][abi]")
{
    const char source[] = "qvn-recording-that-does-not-exist.ts";
    auto* tuner = qvn_td_tuner_create({source, sizeof(source) - 1}, 100, QVN_TD_SOURCE_RECORDING);
    REQUIRE(tuner);
    const auto carrier = [](void*, const qvn_td_carrier*) noexcept {};
    CHECK(qvn_td_actual_carrier(nullptr, nullptr, carrier) == QVN_TD_FAILED);
    CHECK(qvn_td_discoveries(nullptr, nullptr, carrier) == QVN_TD_FAILED);
    CHECK(qvn_td_actual_carrier(tuner, nullptr, nullptr) == QVN_TD_INVALID_REQUEST);
    CHECK(qvn_td_discoveries(tuner, nullptr, nullptr) == QVN_TD_INVALID_REQUEST);
    int called = 0;
    const auto count = [](void* p, const qvn_td_carrier*) noexcept { ++*static_cast<int*>(p); };
    CHECK(qvn_td_actual_carrier(tuner, &called, count) == QVN_TD_OK);
    CHECK(qvn_td_discoveries(tuner, &called, count) == QVN_TD_OK);
    CHECK(called == 0);
    qvn_td_tuner_destroy(tuner);
}

TEST_CASE("Recording inventory has no USB identity and clearing a notice receiver is safe", "[tsduck][abi]")
{
    struct Identity { int calls = 0; int32_t vendor = 0; int32_t product = 0; } identity;
    CHECK(qvn_td_inventory(QVN_TD_SOURCE_RECORDING, &identity,
        [](void* context, qvn_td_text, qvn_td_text, const qvn_td_text*, uint64_t, int32_t vendor, int32_t product) noexcept {
            auto& seen = *static_cast<Identity*>(context);
            ++seen.calls;
            seen.vendor = vendor;
            seen.product = product;
        }) == QVN_TD_OK);
    CHECK(identity.calls == 1);
    CHECK(identity.vendor == -1);
    CHECK(identity.product == -1);
    int32_t quality_notice = 0;
    CHECK(qvn_td_set_notice_cb(&quality_notice, [](void* context, int32_t notice) noexcept {
        *static_cast<int32_t*>(context) = notice;
    }) == QVN_TD_OK);
    CHECK((quality_notice == QVN_TD_NOTICE_QUALITY_AVAILABLE || quality_notice == QVN_TD_NOTICE_QUALITY_UNAVAILABLE));
    CHECK(qvn_td_set_notice_cb(nullptr, nullptr) == QVN_TD_OK);
}

TEST_CASE("ABI v2 carries NIT discoveries, actual generation and explicit pipe refusals across the DLL", "[tsduck][abi]")
{
    using namespace std::chrono_literals;
    const auto base = std::filesystem::temp_directory_path() /
        ("qvn-abi-t2-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    auto xml = base, recording = base;
    xml += ".xml";
    recording += ".ts";
    struct Cleanup {
        std::filesystem::path xml, recording;
        ~Cleanup() { std::error_code error; std::filesystem::remove(xml, error); std::filesystem::remove(recording, error); }
    } cleanup{xml, recording};
    const auto pat = raw_section(0, {0, 0, 0, 0, 0xCB, 0xC1, 0, 0, 0, 0, 0xE0, 0x10, 0x06, 0x0F, 0xE1, 0x00});
    const auto sdt = described_service({'T','V'});
    std::vector<uint8_t> nit{0x40, 0, 0, 0, 1, 0xC1, 0, 0, 0xF0, 0, 0xF0, 0};
    constexpr uint32_t frequency_units = 54600000;
    for (const uint8_t pipe : {uint8_t(0), uint8_t(1)}) {
        const std::array<uint8_t, 21> transport{
            0, static_cast<uint8_t>(0xCB + pipe), 0x21, 0x7C, 0xF0, 15, 0x7F, 13,
            0x04, pipe, 0, 22, 0x03, 0, 0, 0,
            static_cast<uint8_t>(frequency_units >> 24), static_cast<uint8_t>(frequency_units >> 16),
            static_cast<uint8_t>(frequency_units >> 8), static_cast<uint8_t>(frequency_units), 0
        };
        nit.insert(nit.end(), transport.begin(), transport.end());
    }
    nit[11] = static_cast<uint8_t>(nit.size() - 12);
    const auto network = raw_section(0x10, std::move(nit));
    std::array<uint8_t, 188> null_packet{};
    null_packet.fill(0xFF);
    null_packet[0] = 0x47;
    null_packet[1] = 0x1F;
    null_packet[2] = 0xFF;
    null_packet[3] = 0x10;
    {
        std::ofstream file(recording, std::ios::binary);
        for (const auto& bytes : {pat, sdt, network}) {
            file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        for (int at = 0; at < 100; ++at) {
            file.write(reinterpret_cast<const char*>(null_packet.data()), static_cast<std::streamsize>(null_packet.size()));
        }
        REQUIRE(file.good());
    }
    {
        std::string name;
        for (const auto each : recording.generic_u8string()) {
            if (each == u8'&') { name += "&amp;"; }
            else if (each == u8'"') { name += "&quot;"; }
            else if (each == u8'<') { name += "&lt;"; }
            else { name.push_back(static_cast<char>(each)); }
        }
        std::ofstream file(xml);
        file << "<tsduck><tuner type=\"DVB-T\"/><channel frequency=\"546000000\" delivery=\"DVB-T2\""
            << " bandwidth=\"8000000\" file=\"" << name << "\"/></tsduck>";
        REQUIRE(file.good());
    }
    auto xml_utf8 = xml.u8string();
    const std::string source(xml_utf8.begin(), xml_utf8.end());
    auto* tuner = qvn_td_tuner_create({source.data(), source.size()}, 500, QVN_TD_SOURCE_DEVICE);
    REQUIRE(tuner);
    const auto destroy = [&] { qvn_td_tuner_destroy(tuner); };
    struct Guard { std::function<void()> action; ~Guard() { action(); } } guard{destroy};
    const auto discard = [](void*, const qvn_td_service*) noexcept {};
    const auto capture = [](void* raw, const qvn_td_carrier* value) noexcept {
        try { static_cast<std::vector<qvn_td_carrier>*>(raw)->push_back(*value); } catch (...) {}
    };
    qvn_td_carrier carrier{546000000, 8000000, 0, QVN_TD_TERRESTRIAL, -1, 0, 1};
    REQUIRE(qvn_td_tune(tuner, &carrier) == QVN_TD_OK);
    CHECK(qvn_td_services(tuner, nullptr, discard) == QVN_TD_PLP_REQUIRED);
    std::vector<qvn_td_carrier> found, actual;
    CHECK(qvn_td_discoveries(tuner, &found, capture) == QVN_TD_OK);
    CHECK(qvn_td_actual_carrier(tuner, &actual, capture) == QVN_TD_OK);
    REQUIRE(found.size() == 2);
    REQUIRE(actual.size() == 1);
    CHECK(found[0].plp == 0);
    CHECK(found[1].plp == 1);
    CHECK(actual[0].second_generation == 1);
    CHECK(actual[0].plp == -1);
    carrier.plp = 0;
    CHECK(qvn_td_tune(tuner, &carrier) == QVN_TD_OK);
    CHECK(qvn_td_services(tuner, nullptr, discard) == QVN_TD_OK);
    carrier.plp = 1;
    CHECK(qvn_td_tune(tuner, &carrier) == QVN_TD_OK);
    CHECK(qvn_td_services(tuner, nullptr, discard) == QVN_TD_PLP_UNSUPPORTED);
}

TEST_CASE("TSDuck ABI 2.1 retains a bounded diagnostic for each native handle", "[tsduck][abi]")
{
    auto* filter = qvn_td_filter_create(1);
    REQUIRE(filter);
    CHECK(qvn_td_filter_read(filter, nullptr, 188, nullptr, nullptr) == QVN_TD_INVALID_REQUEST);
    std::array<char, 4> short_text{};
    const auto short_size = qvn_td_last_error(nullptr, nullptr, filter, nullptr, short_text.data(), short_text.size());
    CHECK(short_size == short_text.size());
    CHECK(qvn_td_last_error(nullptr, nullptr, filter, nullptr, nullptr, 0) <= 256);
    CHECK(qvn_td_tuner_create({nullptr, 1}, 1, QVN_TD_SOURCE_DEVICE) == nullptr);
    CHECK(qvn_td_last_error(nullptr, nullptr, nullptr, nullptr, nullptr, 0) > 0);
    CHECK(qvn_td_last_error(nullptr, nullptr, filter, nullptr, nullptr, 0) > 0);
    qvn_td_filter_destroy(filter);
}

TEST_CASE("Stream outcome notices distinguish a stopped replay from a callback failure", "[tsduck][abi][stream-notice]")
{
    using namespace std::chrono_literals;
    const auto path = std::filesystem::temp_directory_path() /
        ("qvn-abi-notice-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".ts");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove(path, error); }
    } cleanup{path};
    {
        std::array<uint8_t, 376> bytes{};
        bytes[0] = bytes[188] = 0x47;
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        REQUIRE(file.good());
    }
    const auto utf8 = path.u8string();
    const std::string source(utf8.begin(), utf8.end());
    const qvn_td_carrier carrier{474000000, 8000000, 0, QVN_TD_TERRESTRIAL, -1, 0, 0};
    struct Notices {
        std::atomic<int> ended{0};
        std::atomic<int> failed{0};
        std::array<char, 256> reason{};
        uint64_t reason_size = 0;
    } notices;
    struct Registration { ~Registration() { (void)qvn_td_set_notice_cb(nullptr, nullptr); } } registration;
    REQUIRE(qvn_td_set_notice_cb(&notices, [](void* context, int32_t notice) noexcept {
        auto& value = *static_cast<Notices*>(context);
        if (notice == QVN_TD_NOTICE_STREAM_ENDED) { ++value.ended; }
        if (notice == QVN_TD_NOTICE_STREAM_FAILED) {
            value.reason_size = qvn_td_last_error(nullptr, nullptr, nullptr, nullptr, value.reason.data(), value.reason.size());
            ++value.failed;
        }
    }) == QVN_TD_OK);
    for (const bool fail : {false, true}) {
        struct Gate { std::promise<void> received; std::atomic_flag sent{}; bool fail; };
        Gate gate{std::promise<void>{}, {}, fail};
        auto received = gate.received.get_future();
        auto* stream = qvn_td_stream_create({source.data(), source.size()}, 100, QVN_TD_SOURCE_RECORDING, &gate,
            [](void* context, const uint8_t*, uint64_t) {
                auto& gate = *static_cast<Gate*>(context);
                if (!gate.sent.test_and_set()) { gate.received.set_value(); }
                if (gate.fail) { throw std::runtime_error("test packet callback"); }
            }, [](void*, const qvn_td_event*) noexcept {}, [](void*, const qvn_td_signal*) noexcept {}, [](void*) noexcept {});
        REQUIRE(stream);
        REQUIRE(qvn_td_stream_start(stream, &carrier) == QVN_TD_OK);
        const auto ready = received.wait_for(2s);
        qvn_td_stream_stop(stream);
        qvn_td_stream_destroy(stream);
        REQUIRE(ready == std::future_status::ready);
    }
    CHECK(notices.ended == 1);
    CHECK(notices.failed == 1);
    CHECK(std::string_view(notices.reason.data(), notices.reason_size) == "tuner.failed");
}

TEST_CASE("Clearing a notice recipient waits for an in-flight stream callback", "[tsduck][abi][stream-notice]")
{
    using namespace std::chrono_literals;
    const auto path = std::filesystem::temp_directory_path() /
        ("qvn-abi-drain-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".ts");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove(path, error); }
    } cleanup{path};
    {
        std::array<uint8_t, 376> bytes{};
        bytes[0] = bytes[188] = 0x47;
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        REQUIRE(file.good());
    }
    struct Gate { std::promise<void> received; std::promise<void> entered; std::shared_future<void> release; std::atomic_flag sent{}; };
    std::promise<void> release;
    Gate gate{std::promise<void>{}, std::promise<void>{}, release.get_future().share()};
    auto received = gate.received.get_future();
    auto entered = gate.entered.get_future();
    REQUIRE(qvn_td_set_notice_cb(&gate, [](void* context, int32_t notice) noexcept {
        if (notice != QVN_TD_NOTICE_STREAM_ENDED) { return; }
        auto& gate = *static_cast<Gate*>(context);
        gate.entered.set_value();
        gate.release.wait();
    }) == QVN_TD_OK);
    const auto utf8 = path.u8string();
    const std::string source(utf8.begin(), utf8.end());
    const qvn_td_carrier carrier{474000000, 8000000, 0, QVN_TD_TERRESTRIAL, -1, 0, 0};
    auto* stream = qvn_td_stream_create({source.data(), source.size()}, 100, QVN_TD_SOURCE_RECORDING, &gate,
        [](void* context, const uint8_t*, uint64_t) noexcept {
            auto& gate = *static_cast<Gate*>(context);
            if (!gate.sent.test_and_set()) { gate.received.set_value(); }
        }, [](void*, const qvn_td_event*) noexcept {}, [](void*, const qvn_td_signal*) noexcept {}, [](void*) noexcept {});
    REQUIRE(stream);
    REQUIRE(qvn_td_stream_start(stream, &carrier) == QVN_TD_OK);
    const auto got = received.wait_for(2s);
    auto stopped = std::async(std::launch::async, [stream] { qvn_td_stream_stop(stream); });
    const auto callback_entered = entered.wait_for(2s);
    auto cleared = std::async(std::launch::async, [] { return qvn_td_set_notice_cb(nullptr, nullptr); });
    const auto before_release = cleared.wait_for(100ms);
    release.set_value();
    const auto cleared_status = cleared.wait_for(2s);
    const auto stopped_status = stopped.wait_for(2s);
    CHECK(got == std::future_status::ready);
    CHECK(callback_entered == std::future_status::ready);
    CHECK(before_release == std::future_status::timeout);
    REQUIRE(cleared_status == std::future_status::ready);
    CHECK(cleared.get() == QVN_TD_OK);
    REQUIRE(stopped_status == std::future_status::ready);
    stopped.get();
    qvn_td_stream_destroy(stream);
}

TEST_CASE("A notice callback cannot replace itself reentrantly", "[tsduck][abi][stream-notice]")
{
    int32_t result = QVN_TD_OK;
    REQUIRE(qvn_td_set_notice_cb(&result, [](void* context, int32_t) noexcept {
        *static_cast<int32_t*>(context) = qvn_td_set_notice_cb(nullptr, nullptr);
    }) == QVN_TD_OK);
    CHECK(result == QVN_TD_INVALID_REQUEST);
    CHECK(qvn_td_set_notice_cb(nullptr, nullptr) == QVN_TD_OK);
}
