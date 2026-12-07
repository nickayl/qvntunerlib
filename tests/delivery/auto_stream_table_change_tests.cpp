#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <spdlog/sinks/ostream_sink.h>

#include "adapters/tsduck/tsduck_decoding.hpp"
#include "application/tuned_channel_streams.hpp"
#include "delivery/hdhomerun_frontend.hpp"
#include "delivery/system_recording_lease_ids.hpp"

namespace {
using namespace qvn;
using namespace std::chrono_literals;
using Bytes = std::vector<std::uint8_t>;
constexpr std::size_t packet_size = 188;
constexpr std::uint16_t selected = 1;
constexpr std::uint16_t foreign = 2;

std::uint32_t crc(std::span<const std::uint8_t> bytes)
{
    std::uint32_t sum = 0xffffffff;
    for (const auto byte : bytes) {
        sum ^= static_cast<std::uint32_t>(byte) << 24;
        for (int bit = 0; bit < 8; ++bit) { sum = (sum << 1) ^ ((sum & 0x80000000) ? 0x04c11db7u : 0u); }
    }
    return sum;
}

void word(Bytes& bytes, std::uint16_t value)
{
    bytes.push_back(static_cast<std::uint8_t>(value >> 8));
    bytes.push_back(static_cast<std::uint8_t>(value));
}

Bytes section(std::uint8_t table, std::uint16_t identity, std::uint8_t version, Bytes fields)
{
    Bytes data{table};
    word(data, static_cast<std::uint16_t>(0xb000u | (fields.size() + 9u)));
    word(data, identity);
    data.insert(data.end(), {static_cast<std::uint8_t>(0xc1u | (version << 1)), 0, 0});
    data.insert(data.end(), fields.begin(), fields.end());
    const auto sum = crc(data);
    word(data, static_cast<std::uint16_t>(sum >> 16));
    word(data, static_cast<std::uint16_t>(sum));
    return data;
}

Bytes pat(std::uint8_t version, std::initializer_list<std::pair<std::uint16_t, std::uint16_t>> services)
{
    Bytes fields;
    for (const auto& [service, pid] : services) { word(fields, service); word(fields, static_cast<std::uint16_t>(0xe000 | pid)); }
    return section(0, 77, version, std::move(fields));
}

Bytes pmt(std::uint16_t service, std::uint8_t version, std::uint16_t pcr, std::initializer_list<std::uint16_t> streams)
{
    Bytes fields;
    word(fields, static_cast<std::uint16_t>(0xe000 | pcr));
    word(fields, 0xf000);
    for (const auto pid : streams) { fields.push_back(0x1b); word(fields, static_cast<std::uint16_t>(0xe000 | pid)); word(fields, 0xf000); }
    return section(2, service, version, std::move(fields));
}

void packet(Bytes& output, std::uint16_t pid, std::uint8_t continuity, const Bytes& payload, bool table)
{
    std::array<std::uint8_t, packet_size> packet{};
    packet.fill(0xff);
    packet[0] = 0x47;
    packet[1] = static_cast<std::uint8_t>((pid >> 8) | (table ? 0x40 : 0));
    packet[2] = static_cast<std::uint8_t>(pid);
    packet[3] = static_cast<std::uint8_t>(0x10 | (continuity & 0x0f));
    if (table) { packet[4] = 0; }
    std::copy(payload.begin(), payload.end(), packet.begin() + (table ? 5 : 4));
    output.insert(output.end(), packet.begin(), packet.end());
}

void elementary(Bytes& output, std::uint16_t pid, std::uint8_t continuity, std::uint8_t marker)
{
    packet(output, pid, continuity, Bytes(32, marker), false);
}

class ControlledReception final : public application::MultiplexStream {
public:
    ControlledReception(application::PacketFanOut& packets, std::atomic<application::PacketFanOut*>& active, std::atomic<unsigned>& starts)
        : packets_(packets), active_(active), starts_(starts) {}
    ~ControlledReception() override { stop(); }
    std::expected<void, application::TunerError> start(const domain::Multiplex&) override
    {
        ++starts_;
        active_.store(&packets_);
        return {};
    }
    void stop() override { active_.store(nullptr); packets_.close(); }
private:
    application::PacketFanOut& packets_;
    std::atomic<application::PacketFanOut*>& active_;
    std::atomic<unsigned>& starts_;
};

class ControlledFactory final : public application::ReceptionFactory {
public:
    explicit ControlledFactory(std::shared_ptr<const application::MultiplexDecoding> decoder) : decoder_(std::move(decoder)) {}
    std::unique_ptr<application::MultiplexStream> stream(std::size_t, application::PacketFanOut& packets) override
    {
        return std::make_unique<ControlledReception>(packets, active, starts);
    }
    std::unique_ptr<application::ServiceFilter> filter(domain::ServiceId service) override { return decoder_->filter(service); }
    std::atomic<application::PacketFanOut*> active = nullptr;
    std::atomic<unsigned> starts = 0;
private:
    std::shared_ptr<const application::MultiplexDecoding> decoder_;
};

struct ClientCapture {
    std::mutex mutex;
    Bytes bytes;
    int status = 0;
    std::atomic_bool done = false;
    void receive(std::uint16_t port)
    {
        httplib::Client client("127.0.0.1", port);
        client.set_connection_timeout(2, 0);
        client.set_read_timeout(5, 0);
        const auto result = client.Get("/auto/v1", [&](const char* data, std::size_t size) {
            const std::scoped_lock lock(mutex);
            bytes.insert(bytes.end(), reinterpret_cast<const std::uint8_t*>(data), reinterpret_cast<const std::uint8_t*>(data) + size);
            return true;
        });
        status = result ? result->status : 0;
        done.store(true);
    }
    [[nodiscard]] std::size_t size() { const std::scoped_lock lock(mutex); return bytes.size(); }
};

template<typename Predicate>
bool await(Predicate ready)
{
    const auto until = std::chrono::steady_clock::now() + 3s;
    while (!ready() && std::chrono::steady_clock::now() < until) { std::this_thread::sleep_for(5ms); }
    return ready();
}

std::uint16_t packet_pid(std::span<const std::uint8_t> packet)
{
    return static_cast<std::uint16_t>(((packet[1] & 0x1fu) << 8) | packet[2]);
}

} // namespace

TEST_CASE("Two auto clients follow PMT and PAT changes without foreign packets", "[delivery][frontend][hostile-tables]")
{
    const auto decoder = adapters::TsduckDecoding::open();
    REQUIRE(decoder.has_value());
    ControlledFactory factory(*decoder);
    application::Lineup lineup;
    const auto carrier = std::make_shared<domain::TerrestrialMultiplex>(domain::Frequency::from_hertz(546000000).value(), 8000000, std::nullopt);
    lineup.replace({{{application::ScannedService{1, 77, domain::ServiceId(selected), std::nullopt, "Selected"}, 1}, carrier}});
    application::MultiplexSharing sharing(1, 200ms);
    delivery::SystemRecordingLeaseIds ids;
    application::TunedChannelStreams streams(lineup, sharing, factory, ids, 64 * packet_size);
    std::ostringstream logs;
    auto logger = std::make_shared<spdlog::logger>("fixture", std::make_shared<spdlog::sinks::ostream_sink_mt>(logs));
    delivery::HdHomeRunFrontend frontend({"10AB12CD", "Fixture", "", 1}, lineup, streams, streams, logger);
    const auto port = frontend.start("127.0.0.1", 0);
    REQUIRE(port.has_value());
    ClientCapture first, second;
    {
        const std::jthread one([&] { first.receive(*port); });
        const std::jthread two([&] { second.receive(*port); });
        REQUIRE(await([&] { const auto active = factory.active.load(); return active && active->readers() == 2; }));
        auto* source = factory.active.load();
        REQUIRE(source != nullptr);
        Bytes initial;
        packet(initial, 0, 7, pat(0, {{selected, 0x100}, {foreign, 0x200}}), true);
        packet(initial, 0x100, 4, pmt(selected, 0, 0x110, {0x111, 0x112}), true);
        packet(initial, 0x200, 1, pmt(foreign, 0, 0x210, {0x211}), true);
        elementary(initial, 0x110, 1, 10); elementary(initial, 0x111, 1, 11); elementary(initial, 0x112, 1, 12);
        elementary(initial, 0x211, 1, 99);
        source->publish(initial);
        REQUIRE(await([&] { return first.size() >= 5 * packet_size && second.size() >= 5 * packet_size; }));
        Bytes changed;
        packet(changed, 0, 8, pat(0, {{selected, 0x100}, {foreign, 0x200}}), true);
        packet(changed, 0x100, 5, pmt(selected, 1, 0x114, {0x111, 0x113}), true);
        elementary(changed, 0x110, 2, 90); elementary(changed, 0x112, 2, 91);
        elementary(changed, 0x114, 0, 14); elementary(changed, 0x111, 2, 15); elementary(changed, 0x113, 0, 13);
        elementary(changed, 0x211, 2, 99);
        source->publish(changed);
        REQUIRE(await([&] { return first.size() >= 10 * packet_size && second.size() >= 10 * packet_size; }));
        Bytes moved;
        packet(moved, 0, 9, pat(1, {{selected, 0x101}, {foreign, 0x200}}), true);
        packet(moved, 0x100, 6, pmt(selected, 2, 0x114, {0x111}), true);
        elementary(moved, 0x111, 3, 92);
        packet(moved, 0x101, 0, pmt(selected, 2, 0x115, {0x116}), true);
        elementary(moved, 0x115, 0, 16); elementary(moved, 0x116, 0, 17); elementary(moved, 0x113, 1, 93);
        source->publish(moved);
        REQUIRE(await([&] { return first.size() >= 14 * packet_size && second.size() >= 14 * packet_size; }));
        Bytes vanished;
        packet(vanished, 0, 10, pat(2, {{foreign, 0x200}}), true);
        packet(vanished, 0x101, 1, pmt(selected, 3, 0x115, {0x116}), true);
        elementary(vanished, 0x116, 1, 94); elementary(vanished, 0x211, 3, 99);
        source->publish(vanished);
        source->close();
    }
    CHECK(factory.starts.load() == 1);
    CHECK(first.status == 200);
    CHECK(second.status == 200);
    CHECK(first.bytes == second.bytes);
    REQUIRE(first.bytes.size() == 14 * packet_size);
    const std::array<std::uint16_t, 14> expected_pids{0, 0x100, 0x110, 0x111, 0x112, 0, 0x100, 0x114, 0x111, 0x113, 0, 0x101, 0x115, 0x116};
    const std::array<std::uint8_t, 14> expected_cc{0, 4, 1, 1, 1, 1, 5, 0, 2, 0, 2, 0, 0, 0};
    for (std::size_t at = 0; at < expected_pids.size(); ++at) {
        const auto packet = std::span(first.bytes).subspan(at * packet_size, packet_size);
        INFO(at);
        CHECK(packet[0] == 0x47);
        CHECK(packet_pid(packet) == expected_pids[at]);
        CHECK((packet[3] & 0x0f) == expected_cc[at]);
        if (expected_pids[at] == 0 || expected_pids[at] == 0x100 || expected_pids[at] == 0x101) {
            const auto start = static_cast<std::size_t>(5 + packet[4]);
            const auto length = static_cast<std::size_t>(3 + ((packet[start + 1] & 0x0fu) << 8) + packet[start + 2]);
            REQUIRE(start + length <= packet.size());
            const auto actual = packet.subspan(start, length);
            CHECK(crc(actual) == 0);
            const auto wanted = at == 0 ? pat(0, {{selected, 0x100}}) : at == 5 ? pat(0, {{selected, 0x100}})
                : at == 10 ? pat(1, {{selected, 0x101}}) : at == 1 ? pmt(selected, 0, 0x110, {0x111, 0x112})
                : at == 6 ? pmt(selected, 1, 0x114, {0x111, 0x113}) : pmt(selected, 2, 0x115, {0x116});
            // Independent section creation pins PAT/PMT generation, service and PCR/ES mapping.
            CHECK(std::ranges::equal(actual, wanted));
        }
    }
    CHECK(await([&] { return !sharing.locked_to(0).has_value(); }));
}
