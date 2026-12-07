#include <cstdint>
#include <map>
#include <set>
#include <vector>

#include "adapters/tsduck/tsduck_service_filter.hpp"
#include "tsBinaryTable.h"
#include "tsDuckContext.h"
#include "tsOneShotPacketizer.h"
#include "tsPAT.h"
#include "tsPMT.h"
#include "tsSectionDemux.h"
#include "tsTSPacket.h"
#include "tsTableHandlerInterface.h"

// TSDuck's headers undefine CHECK: Catch comes after them.
#include <catch2/catch_test_macros.hpp>

using qvn::adapters::TsduckServiceFilter;
using qvn::domain::ServiceId;

namespace {

// Builds a multiplex of two services packet by packet.
class Multiplex final {
public:
    void programmes(std::map<std::uint16_t, ts::PID> services, std::uint8_t version = 1)
    {
        ts::PAT table(version, true, 203, ts::PID_NULL);
        for (const auto& [service, map_pid] : services) {
            table.pmts[service] = map_pid;
        }
        append(table, ts::PID_PAT);
    }

    void map(std::uint16_t service, ts::PID map_pid, ts::PID clock, std::vector<ts::PID> streams, std::uint8_t version = 1)
    {
        ts::PMT table(version, true, service, clock);
        for (const ts::PID pid : streams) {
            table.streams[pid].stream_type = 0x1B;
        }
        append(table, map_pid);
    }

    void payload(ts::PID pid, std::uint8_t mark)
    {
        ts::TSPacket packet = ts::NullPacket;
        packet.setPID(pid);
        packet.b[187] = mark;
        add(packet);
    }

    std::vector<std::uint8_t> bytes;

private:
    void append(const ts::AbstractTable& table, ts::PID pid)
    {
        ts::OneShotPacketizer packetizer(duck_, pid);
        packetizer.addTable(duck_, table);
        ts::TSPacketVector packets;
        packetizer.getPackets(packets);
        for (const ts::TSPacket& packet : packets) {
            add(packet);
        }
    }

    // A PID counts its packets across tables, as a real multiplex does.
    void add(ts::TSPacket packet)
    {
        packet.setCC(continuity_[packet.getPID()]++ & 0x0F);
        bytes.insert(bytes.end(), packet.b, packet.b + ts::PKT_SIZE);
    }

    ts::DuckContext duck_;
    std::map<ts::PID, std::uint8_t> continuity_;
};

// Reads back what a filter kept: the PIDs, and the programmes its table names.
class Kept final : private ts::TableHandlerInterface {
public:
    explicit Kept(const std::vector<std::uint8_t>& bytes) : demux_(duck_, this)
    {
        demux_.addPID(ts::PID_PAT);
        for (std::size_t at = 0; at + ts::PKT_SIZE <= bytes.size(); at += ts::PKT_SIZE) {
            ts::TSPacket packet;
            std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(at), ts::PKT_SIZE, packet.b);
            pids.insert(packet.getPID());
            marks.push_back(packet.b[187]);
            demux_.feedPacket(packet);
        }
    }

    std::set<ts::PID> pids;
    std::vector<std::uint8_t> marks;
    std::map<std::uint16_t, ts::PID> programmes;

private:
    void handleTable(ts::SectionDemux&, const ts::BinaryTable& table) override
    {
        const ts::PAT read(duck_, table);
        programmes.clear();
        for (const auto& [service, map_pid] : read.pmts) {
            programmes[service] = map_pid;
        }
    }

    ts::DuckContext duck_;
    ts::SectionDemux demux_;
};

void two_services(Multiplex& multiplex)
{
    multiplex.programmes({{1551, 0x100}, {1552, 0x200}});
    multiplex.map(1551, 0x100, 0x101, {0x101, 0x102});
    multiplex.map(1552, 0x200, 0x201, {0x201, 0x202});
}

} // namespace

TEST_CASE("One service passes with a programme table that names it alone", "[tsduck][filter]")
{
    Multiplex multiplex;
    two_services(multiplex);
    multiplex.payload(0x101, 1);
    multiplex.payload(0x201, 2);
    multiplex.payload(0x102, 3);
    multiplex.programmes({{1551, 0x100}, {1552, 0x200}});
    multiplex.payload(0x202, 4);
    TsduckServiceFilter filter{ServiceId(1551)};
    std::vector<std::uint8_t> kept;

    filter.filter(multiplex.bytes, kept);

    const Kept read(kept);
    CHECK(filter.found());
    CHECK(read.pids == std::set<ts::PID>{ts::PID_PAT, 0x100, 0x101, 0x102});
    CHECK(read.programmes == std::map<std::uint16_t, ts::PID>{{1551, 0x100}});
    CHECK(kept.size() % ts::PKT_SIZE == 0);
}

TEST_CASE("The map table of the service passes once the service is known", "[tsduck][filter]")
{
    Multiplex multiplex;
    two_services(multiplex);
    multiplex.map(1551, 0x100, 0x101, {0x101, 0x102});
    multiplex.map(1552, 0x200, 0x201, {0x201, 0x202});
    TsduckServiceFilter filter{ServiceId(1551)};
    std::vector<std::uint8_t> kept;

    filter.filter(multiplex.bytes, kept);

    const Kept read(kept);
    CHECK(read.pids.contains(0x100));
    CHECK_FALSE(read.pids.contains(0x200));
}

TEST_CASE("A map table that changes mid-stream moves what passes with it", "[tsduck][filter]")
{
    Multiplex multiplex;
    two_services(multiplex);
    multiplex.payload(0x102, 1);
    multiplex.payload(0x103, 2);
    multiplex.map(1551, 0x100, 0x101, {0x101, 0x103}, 2);
    multiplex.payload(0x102, 3);
    multiplex.payload(0x103, 4);
    TsduckServiceFilter filter{ServiceId(1551)};
    std::vector<std::uint8_t> kept;

    filter.filter(multiplex.bytes, kept);

    const Kept read(kept);
    CHECK(std::ranges::count(read.marks, 1) == 1);
    CHECK(std::ranges::count(read.marks, 2) == 0);
    CHECK(std::ranges::count(read.marks, 3) == 0);
    CHECK(std::ranges::count(read.marks, 4) == 1);
}

TEST_CASE("A programme table that moves the map table is followed, and one that drops the service ends it", "[tsduck][filter]")
{
    Multiplex multiplex;
    two_services(multiplex);
    multiplex.programmes({{1551, 0x300}, {1552, 0x200}}, 2);
    multiplex.map(1551, 0x300, 0x301, {0x301});
    multiplex.payload(0x101, 1);
    multiplex.payload(0x301, 2);
    multiplex.programmes({{1552, 0x200}}, 3);
    multiplex.payload(0x301, 3);
    TsduckServiceFilter filter{ServiceId(1551)};
    std::vector<std::uint8_t> kept;

    filter.filter(multiplex.bytes, kept);

    const Kept read(kept);
    CHECK(std::ranges::count(read.marks, 1) == 0);
    CHECK(std::ranges::count(read.marks, 2) == 1);
    CHECK(std::ranges::count(read.marks, 3) == 0);
    CHECK_FALSE(filter.found());
}

TEST_CASE("A service the multiplex never names keeps nothing", "[tsduck][filter]")
{
    Multiplex multiplex;
    two_services(multiplex);
    multiplex.payload(0x101, 1);
    TsduckServiceFilter filter{ServiceId(9999)};
    std::vector<std::uint8_t> kept;

    filter.filter(multiplex.bytes, kept);

    CHECK(kept.empty());
    CHECK_FALSE(filter.found());
}

TEST_CASE("Packets before the tables, without sync or cut short are dropped without harm", "[tsduck][filter]")
{
    Multiplex early;
    early.payload(0x101, 9);
    Multiplex multiplex;
    two_services(multiplex);
    multiplex.payload(0x101, 1);
    std::vector<std::uint8_t> bytes = early.bytes;
    bytes.insert(bytes.end(), multiplex.bytes.begin(), multiplex.bytes.end());
    std::vector<std::uint8_t> broken(ts::PKT_SIZE, 0x00);
    bytes.insert(bytes.end(), broken.begin(), broken.end());
    bytes.insert(bytes.end(), {0x47, 0x01, 0x01});
    TsduckServiceFilter filter{ServiceId(1551)};
    std::vector<std::uint8_t> kept;

    filter.filter(bytes, kept);
    filter.filter({}, kept);

    const Kept read(kept);
    CHECK(std::ranges::count(read.marks, 9) == 0);
    CHECK(std::ranges::count(read.marks, 1) == 1);
    CHECK(kept.size() % ts::PKT_SIZE == 0);
}

TEST_CASE("A multiplex fed one packet at a time gives the same stream as fed whole", "[tsduck][filter]")
{
    Multiplex multiplex;
    two_services(multiplex);
    for (std::uint8_t mark = 1; mark < 40; ++mark) {
        multiplex.payload(mark % 2 == 0 ? 0x101 : 0x201, mark);
        if (mark % 10 == 0) {
            multiplex.programmes({{1551, 0x100}, {1552, 0x200}});
        }
    }
    TsduckServiceFilter whole{ServiceId(1551)};
    TsduckServiceFilter piecewise{ServiceId(1551)};
    std::vector<std::uint8_t> kept_whole;
    std::vector<std::uint8_t> kept_piecewise;

    whole.filter(multiplex.bytes, kept_whole);
    for (std::size_t at = 0; at < multiplex.bytes.size(); at += ts::PKT_SIZE) {
        piecewise.filter(std::span(multiplex.bytes).subspan(at, ts::PKT_SIZE), kept_piecewise);
    }

    CHECK(kept_whole == kept_piecewise);
    CHECK_FALSE(kept_whole.empty());
}