/// @file
/// Reads the signalled tables of a transport stream file.

#pragma once

#include "signalled_table.hpp"

#include <tsReport.h>
#include <tsSectionDemux.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace qvn::probe {

/// Why a file produced no report.
enum class ProbeError {
    /// The file cannot be opened.
    unreadable,
    /// The file holds no transport packet.
    no_packets,
};

/// What a file signalled.
struct ProbeReport {
    /// The distinct tables decoded, one line each, an EIT section counting as a table.
    std::vector<std::string> tables;
    /// The kinds of table the file did not carry.
    std::vector<std::string_view> missing;
    /// The number of packets read.
    std::uint64_t packets = 0;
    /// The number of packets dropped for a wrong sync byte.
    std::uint64_t unsynchronised = 0;
    /// The number of sections the demultiplexer dropped for a wrong CRC.
    std::uint64_t wrong_crc = 0;
    /// The number of bytes after the last whole packet.
    std::uintmax_t trailing_bytes = 0;
};

/// Feeds a transport stream file to a section demultiplexer and decodes the kinds it is given.
/// An instance reads one file at a time.
class TableProbe final : private ts::TableHandlerInterface, private ts::SectionHandlerInterface {
public:
    /// @param log Where progress, anomalies and failures are written. It must outlive the probe.
    /// @param kinds The kinds of table to look for. They must outlive the probe.
    TableProbe(ts::Report& log, std::span<const std::unique_ptr<const SignalledTable>> kinds);

    /// Reads a file once, from its first packet to its last.
    /// @param path The transport stream file.
    /// @return What the file signalled, or the reason it could not be read.
    [[nodiscard]] std::expected<ProbeReport, ProbeError> read(const std::filesystem::path& path);

private:
    void handleTable(ts::SectionDemux& demux, const ts::BinaryTable& table) override;
    void handleSection(ts::SectionDemux& demux, const ts::Section& section) override;

    [[nodiscard]] const SignalledTable* kind_of(ts::PID pid, ts::TID tid, Delivery delivery) const;
    void accept(const SignalledTable& kind, const ts::BinaryTable& table);

    ts::Report& _log;
    std::span<const std::unique_ptr<const SignalledTable>> _kinds;
    ts::DuckContext _duck;
    std::set<std::string> _seen;
    std::set<std::string_view> _found;
    ProbeReport _report;
};

}  // namespace qvn::probe
