#include "../support/recording_telemetry.hpp"
#include <chrono>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <string>
#include <stdexcept>
#include <vector>

#include "adapters/tsduck/ts_file_reception.hpp"
#include "adapters/tsduck/ts_file_tuner.hpp"
#include "tsDuckContext.h"
#include "tsNIT.h"
#include "tsOneShotPacketizer.h"
#include "tsSDT.h"
#include "tsServiceDescriptor.h"
#include "tsTSPacket.h"

// TSDuck's headers undefine CHECK: Catch comes after them.
#include <catch2/catch_test_macros.hpp>

using namespace std::chrono_literals;
using qvn::adapters::TsFileMultiplexStream;
using qvn::adapters::TsFileTuner;
using qvn::application::TunerError;
using qvn::domain::Frequency;
using qvn::domain::TerrestrialMultiplex;

namespace {

using Bytes = std::vector<std::uint8_t>;

const TerrestrialMultiplex any_carrier(Frequency::from_hertz(474'000'000).value(), 8'000'000u, std::nullopt);

/// @brief Owns a temporary recording for one case.
class Recording final {
public:
    explicit Recording(const Bytes& bytes, const std::string& name)
        : path_(std::filesystem::temp_directory_path() / ("qvn-" + name + ".ts"))
    {
        std::ofstream(path_, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }

    ~Recording()
    {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }

    [[nodiscard]] const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

void append(Bytes& bytes, const ts::AbstractTable& table, ts::PID pid)
{
    ts::DuckContext duck;
    ts::OneShotPacketizer packetizer(duck, pid);
    packetizer.addTable(duck, table);
    ts::TSPacketVector packets;
    packetizer.getPackets(packets);
    for (const ts::TSPacket& packet : packets) {
        bytes.insert(bytes.end(), packet.b, packet.b + ts::PKT_SIZE);
    }
}

void fill(Bytes& bytes, std::size_t packets)
{
    for (std::size_t at = 0; at < packets; ++at) {
        bytes.insert(bytes.end(), ts::NullPacket.b, ts::NullPacket.b + ts::PKT_SIZE);
    }
}

Bytes described_multiplex(bool numbered)
{
    ts::DuckContext duck;
    ts::SDT description(true, 1, true, 203, 8572);
    for (const auto& [service, name] : std::map<std::uint16_t, std::u16string>{{1551, u"Rai 1"}, {1552, u"Rai 2"}}) {
        description.services[service].descs.add(duck, ts::ServiceDescriptor(1, u"Rai", ts::UString(name)));
    }
    ts::NIT network(true, 1, true, 12289);
    const std::uint8_t numbers[] = {0x83, 0x04, 0x06, 0x0F, 0xFC, 0x01};
    network.transports[ts::TransportStreamId(203, 8572)].descs.add(numbers, sizeof(numbers));

    Bytes bytes;
    append(bytes, description, 0x11);
    if (numbered) {
        append(bytes, network, 0x10);
    }
    fill(bytes, 4);
    return bytes;
}

Bytes clocked(std::uint64_t ticks_between, std::size_t packets_between)
{
    Bytes bytes;
    for (int reference = 0; reference < 2; ++reference) {
        ts::TSPacket packet = ts::NullPacket;
        packet.setPID(0x100);
        packet.setPCR(1'000 + static_cast<std::uint64_t>(reference) * ticks_between, true);
        bytes.insert(bytes.end(), packet.b, packet.b + ts::PKT_SIZE);
        if (reference == 0) {
            fill(bytes, packets_between - 1);
        }
    }
    return bytes;
}

} // namespace

TEST_CASE("A recording lists the services it describes, numbered as its network says", "[tsduck][file]")
{
    const Recording recording(described_multiplex(true), "numbered");
    TsFileTuner tuner(recording.path());

    REQUIRE(tuner.tune(any_carrier).has_value());
    const auto services = tuner.read_services();

    REQUIRE(services.has_value());
    REQUIRE(services->size() == 2);
    CHECK((*services)[0].name == "Rai 1");
    CHECK((*services)[0].original_network == 8572);
    CHECK((*services)[0].transport_stream == 203);
    REQUIRE((*services)[0].lcn.has_value());
    CHECK((*services)[0].lcn->value() == 1);
    CHECK_FALSE((*services)[1].lcn.has_value());
}

TEST_CASE("A recording with no network table still lists its services, unnumbered", "[tsduck][file]")
{
    const Recording recording(described_multiplex(false), "unnumbered");

    const auto services = TsFileTuner(recording.path()).read_services();

    REQUIRE(services.has_value());
    REQUIRE(services->size() == 2);
    CHECK_FALSE((*services)[0].lcn.has_value());
}

TEST_CASE("A file that is missing, too short, no transport stream or without tables is refused by name", "[tsduck][file]")
{
    const Recording words(Bytes(1000, 'a'), "words");
    const Recording brief(Bytes(188, 0x47), "brief");
    Bytes bare;
    fill(bare, 3);
    const Recording silent(bare, "silent");

    CHECK(TsFileTuner("qvn-no-such.ts").tune(any_carrier).error() == TunerError::gone);
    CHECK(TsFileTuner("qvn-no-such.ts").read_services().error() == TunerError::gone);
    CHECK(TsFileTuner(words.path()).tune(any_carrier).error() == TunerError::no_signal);
    CHECK(TsFileTuner(brief.path()).tune(any_carrier).error() == TunerError::no_signal);
    CHECK(TsFileTuner(silent.path()).tune(any_carrier).has_value());
    CHECK(TsFileTuner(silent.path()).read_services().error() == TunerError::no_signal);
}

TEST_CASE("The pace comes from two clock references of one stream, else the fallback", "[tsduck][file]")
{
    // 100 packets in 2,700,000 ticks, a tenth of a second.
    CHECK(TsFileMultiplexStream::pace_of(clocked(2'700'000, 100)) == 100u * 188 * 8 * 10);
    CHECK(TsFileMultiplexStream::pace_of(clocked(0, 100)) == TsFileMultiplexStream::fallback_bits_per_second);
    CHECK(TsFileMultiplexStream::pace_of({}) == TsFileMultiplexStream::fallback_bits_per_second);
}

TEST_CASE("A replay publishes the recording again and again until it is stopped, at its pace", "[tsduck][file]")
{
    Bytes bytes;
    fill(bytes, 50);
    const Recording recording(bytes, "loop");
    qvn::application::PacketFanOut packets(64 * 1024 * 1024);
    qvn::testing::RecordingTelemetry telemetry;
    qvn::application::GuideStore events(8, telemetry);
    qvn::application::SignalBoard signal(1);
    TsFileMultiplexStream stream(recording.path(), packets, events, signal, 0);
    const auto reader = packets.subscribe();

    const auto began = std::chrono::steady_clock::now();
    REQUIRE(stream.start(any_carrier).has_value());
    std::size_t received = 0;
    while (received < bytes.size() * 20 && std::chrono::steady_clock::now() - began < 10s) {
        if (const auto chunk = reader->read(100ms)) {
            received += chunk->size();
        }
    }
    const auto took = std::chrono::steady_clock::now() - began;
    CHECK(signal.read(0).has_value());
    stream.stop();

    CHECK(received >= bytes.size() * 20);
    // The fallback rate requires at least 75 ms.
    CHECK(took >= 60ms);
    CHECK_FALSE(signal.read(0).has_value());
}

namespace {
/// @brief Counts stream outcome notifications.
class CountStreamDiagnostic final : public qvn::application::StreamDiagnostic {
public:
    void ended() noexcept override { ++normal; }
    void failed(TunerError reason) noexcept override { last = reason; ++failures; }
    std::atomic<int> normal{0};
    std::atomic<int> failures{0};
    std::atomic<TunerError> last{TunerError::busy};
};
}

TEST_CASE("Replay reports normal shutdown and callback failures without throwing from its thread", "[tsduck][file][diagnostic]")
{
    Bytes bytes;
    fill(bytes, 50);
    const Recording recording(bytes, "diagnostic");
    const auto run = [&](bool packet_fails, bool end_fails) {
        auto diagnostic = std::make_shared<CountStreamDiagnostic>();
        std::promise<void> received;
        std::atomic_flag announced{};
        auto ready = received.get_future();
        qvn::adapters::StreamOutput output{
            [&](std::span<const std::uint8_t>) {
                if (!announced.test_and_set()) { received.set_value(); }
                if (packet_fails) { throw std::runtime_error("packet"); }
            },
            [](qvn::application::GuideEvent) {},
            [](const qvn::application::SignalReading&) {},
            [&] { if (end_fails) { throw std::runtime_error("end"); } },
            diagnostic,
        };
        TsFileMultiplexStream stream(recording.path(), std::move(output));
        REQUIRE(stream.start(any_carrier));
        REQUIRE(ready.wait_for(2s) == std::future_status::ready);
        stream.stop();
        CHECK(diagnostic->failures == (packet_fails || end_fails ? 1 : 0));
        CHECK(diagnostic->normal == (packet_fails || end_fails ? 0 : 1));
        if (packet_fails || end_fails) { CHECK(diagnostic->last == TunerError::failed); }
    };
    run(false, false);
    run(true, false);
    run(false, true);
}
