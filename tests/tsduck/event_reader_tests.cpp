#include "../support/recording_telemetry.hpp"
#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "adapters/tsduck/tsduck_event_reader.hpp"
#include "tsDuckContext.h"
#include "tsOneShotPacketizer.h"
#include "tsSection.h"
#include "tsTSPacket.h"

// TSDuck's headers undefine CHECK: Catch comes after them.
#include <catch2/catch_test_macros.hpp>

using namespace std::chrono_literals;
using qvn::adapters::TsduckEventReader;
using qvn::application::GuideEvent;
using qvn::application::GuideStore;

namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr ts::PID event_pid = 0x12;
const std::chrono::sys_days day = std::chrono::year(2026) / 12 / 7;
const std::chrono::sys_seconds noon = day + 12h;

Bytes text(std::string_view written)
{
    return Bytes(written.begin(), written.end());
}

Bytes short_event(const Bytes& title, const Bytes& description = {})
{
    Bytes descriptor{0x4D, static_cast<std::uint8_t>(5 + title.size() + description.size()), 'i', 't', 'a',
        static_cast<std::uint8_t>(title.size())};
    descriptor.insert(descriptor.end(), title.begin(), title.end());
    descriptor.push_back(static_cast<std::uint8_t>(description.size()));
    descriptor.insert(descriptor.end(), description.begin(), description.end());
    return descriptor;
}

/// @brief Builds an event with packed start time and duration.
/// @param id The event identifier.
/// @param start The packed start time.
/// @param length The packed duration.
/// @param descriptors The descriptor bytes.
/// @param claimed_descriptors The declared descriptor length.
/// @return The encoded event.
Bytes event(std::uint16_t id, std::initializer_list<std::uint8_t> start, std::initializer_list<std::uint8_t> length, const Bytes& descriptors,
    std::size_t claimed_descriptors = SIZE_MAX)
{
    const auto julian = static_cast<std::uint16_t>(day.time_since_epoch().count() + 40587);
    const std::size_t loop = claimed_descriptors == SIZE_MAX ? descriptors.size() : claimed_descriptors;
    Bytes written{static_cast<std::uint8_t>(id >> 8), static_cast<std::uint8_t>(id), static_cast<std::uint8_t>(julian >> 8),
        static_cast<std::uint8_t>(julian)};
    written.insert(written.end(), start);
    written.insert(written.end(), length);
    written.push_back(static_cast<std::uint8_t>(0x80 | (loop >> 8)));
    written.push_back(static_cast<std::uint8_t>(loop));
    written.insert(written.end(), descriptors.begin(), descriptors.end());
    return written;
}

/// @brief Packetizes sections with independent PID counters.
class Air final {
public:
    void section(std::uint8_t table, std::uint16_t service, std::initializer_list<Bytes> events, ts::PID pid = event_pid,
        std::uint8_t version = 1)
    {
        Bytes payload{0x00, 0xCB, 0x21, 0x7C, 0x00, table};
        for (const Bytes& each : events) {
            payload.insert(payload.end(), each.begin(), each.end());
        }
        const auto built = std::make_shared<ts::Section>(table, true, service, version, true, std::uint8_t(0), std::uint8_t(0),
            payload.data(), payload.size(), pid);
        ts::OneShotPacketizer packetizer(duck_, pid);
        packetizer.addSection(built);
        ts::TSPacketVector packets;
        packetizer.getPackets(packets);
        for (ts::TSPacket packet : packets) {
            packet.setCC(continuity_[pid]++ & 0x0F);
            bytes.insert(bytes.end(), packet.b, packet.b + ts::PKT_SIZE);
        }
    }

    Bytes bytes;

private:
    ts::DuckContext duck_;
    std::map<ts::PID, std::uint8_t> continuity_;
};

std::vector<GuideEvent> read(const Bytes& packets, std::size_t capacity = 64)
{
    qvn::testing::RecordingTelemetry telemetry;
    GuideStore store(capacity, telemetry);
    TsduckEventReader reader(store, [] { return noon; });
    reader.read(packets);
    return store.events();
}

} // namespace

TEST_CASE("An event is read with its service, its stream, its network, its start and its length", "[tsduck][guide]")
{
    Air air;
    air.section(0x4E, 1551, {event(0x1234, {0x20, 0x30, 0x00}, {0x01, 0x45, 0x30}, short_event(text("Telegiornale"), text("Le notizie")))});

    const auto events = read(air.bytes);

    REQUIRE(events.size() == 1);
    CHECK(events[0].original_network == 0x217C);
    CHECK(events[0].transport_stream == 0x00CB);
    CHECK(events[0].service.value() == 1551);
    CHECK(events[0].event == 0x1234);
    CHECK(events[0].starts == day + 20h + 30min);
    CHECK(events[0].lasts == 1h + 45min + 30s);
    CHECK(events[0].title == "Telegiornale");
    CHECK(events[0].description == "Le notizie");
}

TEST_CASE("Italian accents written the broadcast way arrive as UTF-8", "[tsduck][guide]")
{
    Air air;
    const Bytes title{'C', 'i', 't', 't', 0xC1, 'a', ' ', 0xC1, 'e', ' ', 'p', 'i', 0xC1, 'u'};
    Bytes marked{0x15};
    for (const char each : std::string_view("Perch\xC3\xA9 s\xC3\xAC")) {
        marked.push_back(static_cast<std::uint8_t>(each));
    }
    air.section(0x4E, 1, {event(1, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(title, marked))});

    const auto events = read(air.bytes);

    REQUIRE(events.size() == 1);
    CHECK(events[0].title == "Citt\xC3\xA0 \xC3\xA8 pi\xC3\xB9");
    CHECK(events[0].description == "Perch\xC3\xA9 s\xC3\xAC");
}

TEST_CASE("Text that is not what its marker says keeps its event and the one after it", "[tsduck][guide]")
{
    Air air;
    air.section(0x4E, 1,
        {event(1, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(Bytes{0x15, 'a', 0xC3, 0x28, 0xFF, 'b', 0xE2, 0x82})),
            event(2, {0x14, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Dopo")))});

    const auto events = read(air.bytes);

    REQUIRE(events.size() == 2);
    CHECK(events[0].title.find('a') != std::string::npos);
    CHECK(events[1].title == "Dopo");
}

TEST_CASE("Emphasis marks leave a title and a broadcast line break becomes a space", "[tsduck][guide]")
{
    Air air;
    air.section(0x4E, 1, {event(1, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(Bytes{0x86, 'F', 'i', 'l', 'm', 0x87, 0x8A, 'o', 'r', 'a'}))});

    const auto events = read(air.bytes);

    REQUIRE(events.size() == 1);
    CHECK(events[0].title == "Film ora");
}

TEST_CASE("A section whose checksum is wrong is passed over and the next whole one is read", "[tsduck][guide]")
{
    Air air;
    air.section(0x4E, 1, {event(1, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Guasto")))});
    const std::size_t broken = air.bytes.size();
    air.bytes[40] ^= 0x01;
    air.section(0x4E, 2, {event(2, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Intero")))});

    qvn::testing::RecordingTelemetry telemetry;

    GuideStore store(8, telemetry);
    TsduckEventReader reader(store, [] { return noon; });
    reader.read(std::span(air.bytes).first(broken));
    CHECK(store.size() == 0);
    reader.read(std::span(air.bytes).subspan(broken));

    const auto events = store.events();
    REQUIRE(events.size() == 1);
    CHECK(events[0].title == "Intero");
}

TEST_CASE("An event whose start or length is not a time is passed over, the others of its section kept", "[tsduck][guide]")
{
    Air air;
    air.section(0x4E, 1,
        {event(1, {0x25, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Ora 25"))),
            event(2, {0x13, 0x6A, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Minuto A"))),
            event(3, {0xFF, 0xFF, 0xFF}, {0x01, 0x00, 0x00}, short_event(text("Senza inizio"))),
            event(4, {0x13, 0x00, 0x00}, {0x01, 0x60, 0x00}, short_event(text("Durata 60"))),
            event(5, {0x13, 0x00, 0x60}, {0x01, 0x00, 0x00}, short_event(text("Secondo 60"))),
            event(6, {0x23, 0x59, 0x59}, {0x99, 0x59, 0x59}, short_event(text("Buono")))});

    const auto events = read(air.bytes);

    REQUIRE(events.size() == 1);
    CHECK(events[0].event == 6);
    CHECK(events[0].starts == day + 23h + 59min + 59s);
    CHECK(events[0].lasts == 99h + 59min + 59s);
}

TEST_CASE("Descriptors that claim more than their section holds end the section, earlier events kept", "[tsduck][guide]")
{
    Air air;
    air.section(0x4E, 1,
        {event(1, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Primo"))),
            event(2, {0x14, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Tronco")), 4000)});

    const auto events = read(air.bytes);

    REQUIRE(events.size() == 1);
    CHECK(events[0].title == "Primo");
}

TEST_CASE("A descriptor longer than its loop, or a title longer than its descriptor, leaves the event untitled", "[tsduck][guide]")
{
    Air air;
    Bytes long_title = short_event(text("Titolo"));
    long_title[5] = 200;
    air.section(0x4E, 1,
        {event(1, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, Bytes{0x4D, 0x40, 'i', 't', 'a'}),
            event(2, {0x14, 0x00, 0x00}, {0x01, 0x00, 0x00}, long_title),
            event(3, {0x15, 0x00, 0x00}, {0x01, 0x00, 0x00}, Bytes{0x4D, 0x02, 'i', 't'}),
            event(4, {0x16, 0x00, 0x00}, {0x01, 0x00, 0x00}, Bytes{0x4D}),
            event(5, {0x17, 0x00, 0x00}, {0x01, 0x00, 0x00}, {})});

    const auto events = read(air.bytes);

    REQUIRE(events.size() == 5);
    for (const GuideEvent& each : events) {
        CHECK(each.title.empty());
        CHECK(each.description.empty());
    }
}

TEST_CASE("The first whole short event descriptor names the event, past descriptors of other kinds", "[tsduck][guide]")
{
    Air air;
    Bytes descriptors{0x54, 0x02, 0x10, 0x00};
    const Bytes first = short_event(text("Primo"));
    const Bytes second = short_event(text("Secondo"));
    descriptors.insert(descriptors.end(), first.begin(), first.end());
    descriptors.insert(descriptors.end(), second.begin(), second.end());
    air.section(0x4E, 1, {event(1, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, descriptors)});

    const auto events = read(air.bytes);

    REQUIRE(events.size() == 1);
    CHECK(events[0].title == "Primo");
}

TEST_CASE("Schedules and other streams are read; other tables and other PIDs are not", "[tsduck][guide]")
{
    Air air;
    air.section(0x4F, 1, {event(1, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Altro flusso")))});
    air.section(0x50, 2, {event(2, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Palinsesto")))});
    air.section(0x6F, 3, {event(3, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Ultima tabella")))});
    air.section(0x42, 4, {event(4, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Non una guida")))});
    air.section(0x70, 5, {event(5, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Oltre")))});
    air.section(0x4E, 6, {event(6, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Altro PID")))}, 0x13);

    const auto events = read(air.bytes);

    REQUIRE(events.size() == 3);
    CHECK(events[0].service.value() == 1);
    CHECK(events[1].service.value() == 2);
    CHECK(events[2].service.value() == 3);
}

TEST_CASE("An event announced again under a new version replaces the one kept", "[tsduck][guide]")
{
    Air air;
    air.section(0x4E, 1, {event(1, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Prima")))});
    air.section(0x4E, 1, {event(1, {0x13, 0x30, 0x00}, {0x02, 0x00, 0x00}, short_event(text("Poi")))}, event_pid, 2);

    const auto events = read(air.bytes);

    REQUIRE(events.size() == 1);
    CHECK(events[0].title == "Poi");
    CHECK(events[0].starts == day + 13h + 30min);
}

TEST_CASE("Packets cut short, without sync or carrying nothing are read without an event", "[tsduck][guide]")
{
    Air air;
    air.section(0x4E, 1, {event(1, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Intero")))});
    Bytes cut(air.bytes.begin(), air.bytes.begin() + 100);
    Bytes unsynced = air.bytes;
    unsynced[0] = 0x00;

    CHECK(read({}).empty());
    CHECK(read(cut).empty());
    CHECK(read(unsynced).empty());
    CHECK(read(Bytes(188 * 3, 0xFF)).empty());
    CHECK(read(air.bytes).size() == 1);
}

TEST_CASE("An event that has ended is not kept, and a full store loses none it holds", "[tsduck][guide]")
{
    Air air;
    air.section(0x4E, 1,
        {event(1, {0x10, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Finito"))),
            event(2, {0x11, 0x30, 0x00}, {0x01, 0x00, 0x00}, short_event(text("In onda"))),
            event(3, {0x13, 0x00, 0x00}, {0x01, 0x00, 0x00}, short_event(text("Prossimo")))});

    const auto events = read(air.bytes, 1);

    REQUIRE(events.size() == 1);
    CHECK(events[0].title == "In onda");
}
