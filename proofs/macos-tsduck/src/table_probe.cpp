#include "table_probe.hpp"

#include <tsSection.h>
#include <tsTSFile.h>
#include <tsTSPacket.h>

#include <algorithm>
#include <array>
#include <format>
#include <ranges>
#include <system_error>
#include <utility>

namespace qvn::probe {
namespace {

constexpr int trace_level = ts::Severity::Debug + 1;

}  // namespace

TableProbe::TableProbe(ts::Report& log, std::span<const std::unique_ptr<const SignalledTable>> kinds) :
    _log(log),
    _kinds(kinds),
    _duck(&log)
{
}

std::expected<ProbeReport, ProbeError> TableProbe::read(const std::filesystem::path& path)
{
    _report = {};
    _seen.clear();
    _found.clear();

    std::error_code failure;
    const std::uintmax_t size = std::filesystem::file_size(path, failure);
    ts::TSFile file(&_log);
    // A repeat count of zero would loop over the file for ever.
    if (failure || !file.openRead(path, 1, 0)) {
        _log.error(u"cannot read %s", ts::UString::FromUTF8(path.string()));
        return std::unexpected(ProbeError::unreadable);
    }

    ts::SectionDemux demux(_duck, this, this);
    for (const auto& kind : _kinds) {
        demux.addPID(kind->pid());
    }

    std::array<ts::TSPacket, 256> buffer;
    while (const std::size_t count = file.readPackets(buffer.data(), nullptr, buffer.size())) {
        for (const ts::TSPacket& packet : buffer | std::views::take(count)) {
            ++_report.packets;
            // TSFile checks the sync byte of the first packet only.
            if (packet.hasValidSync()) {
                demux.feedPacket(packet);
            }
            else {
                ++_report.unsynchronised;
                _log.log(trace_level, u"packet %d has no sync byte", _report.packets);
            }
        }
    }

    if (_report.packets == 0) {
        _log.error(u"no transport packet in %s", ts::UString::FromUTF8(path.string()));
        return std::unexpected(ProbeError::no_packets);
    }

    const std::size_t trailer = file.packetFormat() == ts::TSPacketFormat::RS204 ? ts::RS_SIZE : 0;
    // TSFile drops an incomplete last packet without saying so.
    _report.trailing_bytes = size % (ts::PKT_SIZE + file.packetHeaderSize() + trailer);
    ts::SectionDemux::Status status;
    demux.getStatus(status);
    _report.wrong_crc = status.wrong_crc;
    file.close();

    if (_report.trailing_bytes != 0) {
        _log.warning(u"%d byte(s) after the last whole packet were ignored", _report.trailing_bytes);
    }
    if (_report.unsynchronised != 0) {
        _log.warning(u"%d packet(s) without a sync byte were dropped", _report.unsynchronised);
    }
    if (_report.wrong_crc != 0) {
        _log.warning(u"%d section(s) with a wrong CRC were dropped", _report.wrong_crc);
    }

    _report.missing = _kinds
        | std::views::transform([](const auto& kind) { return kind->name(); })
        | std::views::filter([this](std::string_view name) { return !_found.contains(name); })
        | std::ranges::to<std::vector>();
    _log.verbose(u"%d packet(s), %d table line(s)", _report.packets, _report.tables.size());
    return std::move(_report);
}

void TableProbe::handleTable(ts::SectionDemux&, const ts::BinaryTable& table)
{
    if (const SignalledTable* kind = kind_of(table.sourcePID(), table.tableId(), Delivery::whole_table)) {
        accept(*kind, table);
    }
}

void TableProbe::handleSection(ts::SectionDemux&, const ts::Section& section)
{
    _log.log(trace_level, u"section 0x%X of table 0x%X on PID %d", section.sectionNumber(), section.tableId(), section.sourcePID());
    if (const SignalledTable* kind = kind_of(section.sourcePID(), section.tableId(), Delivery::every_section)) {
        // Packing renumbers a lone section into a complete table that TSDuck can decode.
        ts::BinaryTable table;
        if (table.addSection(std::make_shared<ts::Section>(section, ts::ShareMode::COPY)) && table.packSections()) {
            accept(*kind, table);
        }
        else {
            _log.warning(u"a %s section cannot be packed into a table", ts::UString::FromUTF8(std::string(kind->name())));
        }
    }
}

const SignalledTable* TableProbe::kind_of(ts::PID pid, ts::TID tid, Delivery delivery) const
{
    const auto match = std::ranges::find_if(_kinds, [&](const auto& kind) {
        return kind->pid() == pid && kind->delivery() == delivery && kind->carries(tid);
    });
    return match == _kinds.end() ? nullptr : match->get();
}

void TableProbe::accept(const SignalledTable& kind, const ts::BinaryTable& table)
{
    const std::optional<std::string> summary = kind.describe(_duck, table);
    if (!summary) {
        _log.warning(u"a %s table does not decode", ts::UString::FromUTF8(std::string(kind.name())));
        return;
    }
    _found.insert(kind.name());
    std::string line = std::format("{}: {}", kind.name(), *summary);
    // Tables repeat for the whole stream; each distinct line is reported once.
    if (_seen.insert(line).second) {
        _log.debug(u"%s", ts::UString::FromUTF8(line));
        _report.tables.push_back(std::move(line));
    }
}

}  // namespace qvn::probe
