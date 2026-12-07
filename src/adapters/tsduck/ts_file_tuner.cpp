#include "adapters/tsduck/ts_file_tuner.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <map>
#include <optional>
#include <utility>

#include "tsBinaryTable.h"
#include "tsDescriptor.h"
#include "tsDuckContext.h"
#include "tsNIT.h"
#include "tsSDT.h"
#include "tsSectionDemux.h"
#include "tsTSPacket.h"
#include "tsTableHandlerInterface.h"

namespace qvn::adapters {

namespace {

constexpr ts::PID network_pid = 0x0010;
constexpr ts::PID description_pid = 0x0011;
constexpr std::uint8_t channel_number_tag = 0x83;
// About 75 MB: tables repeat every few seconds of a multiplex.
constexpr std::size_t most_packets = 400'000;

// Gathers the description of this stream's services and the numbers its network gives them.
class Tables final : private ts::TableHandlerInterface {
public:
    Tables() : demux_(duck_, this)
    {
        demux_.addPID(network_pid);
        demux_.addPID(description_pid);
    }

    void feed(const ts::TSPacket& packet) { demux_.feedPacket(packet); }

    [[nodiscard]] bool complete() const noexcept { return described_.has_value() && numbered_; }

    [[nodiscard]] std::optional<std::vector<application::ScannedService>> services() const
    {
        if (!described_) {
            return std::nullopt;
        }
        std::vector<application::ScannedService> listed = *described_;
        for (application::ScannedService& each : listed) {
            const auto number = numbers_.find({each.transport_stream, each.service.value()});
            if (number != numbers_.end()) {
                if (const auto lcn = domain::Lcn::from(number->second)) {
                    each.lcn = *lcn;
                }
            }
        }
        return listed;
    }

private:
    void handleTable(ts::SectionDemux&, const ts::BinaryTable& table) override
    {
        if (table.tableId() == ts::TID_SDT_ACT) {
            describe(ts::SDT(duck_, table));
        } else if (table.tableId() == ts::TID_NIT_ACT) {
            number(ts::NIT(duck_, table));
        }
    }

    void describe(const ts::SDT& table)
    {
        if (!table.isValid()) {
            return;
        }
        std::vector<application::ScannedService> listed;
        for (const auto& [id, service] : table.services) {
            listed.push_back(application::ScannedService{table.onetw_id, table.ts_id, domain::ServiceId(id), std::nullopt,
                service.serviceName(duck_).toUTF8()});
        }
        described_ = std::move(listed);
    }

    void number(const ts::NIT& table)
    {
        if (!table.isValid()) {
            return;
        }
        for (const auto& [stream, transport] : table.transports) {
            for (std::size_t at = 0; at < transport.descs.count(); ++at) {
                const ts::Descriptor& descriptor = transport.descs[at];
                if (descriptor.tag() != channel_number_tag) {
                    continue;
                }
                const std::uint8_t* const body = descriptor.payload();
                for (std::size_t entry = 0; entry + 4 <= descriptor.payloadSize(); entry += 4) {
                    const auto service = static_cast<std::uint16_t>((body[entry] << 8) | body[entry + 1]);
                    numbers_[{stream.transport_stream_id, service}] = ((body[entry + 2] & 0x03) << 8) | body[entry + 3];
                }
            }
        }
        numbered_ = true;
    }

    ts::DuckContext duck_;
    ts::SectionDemux demux_;
    std::optional<std::vector<application::ScannedService>> described_;
    std::map<std::pair<std::uint16_t, std::uint16_t>, int> numbers_;
    bool numbered_ = false;
};

} // namespace

TsFileTuner::TsFileTuner(std::filesystem::path recording) : recording_(std::move(recording)) {}

std::expected<void, application::TunerError> TsFileTuner::tune(const domain::Multiplex&)
{
    std::ifstream file(recording_, std::ios::binary);
    if (!file) {
        return std::unexpected(application::TunerError::gone);
    }
    std::array<char, ts::PKT_SIZE * 2> start{};
    file.read(start.data(), start.size());
    if (file.gcount() < static_cast<std::streamsize>(start.size()) || start[0] != ts::SYNC_BYTE || start[ts::PKT_SIZE] != ts::SYNC_BYTE) {
        return std::unexpected(application::TunerError::no_signal);
    }
    return {};
}

std::expected<std::vector<application::ScannedService>, application::TunerError> TsFileTuner::read_services()
{
    std::ifstream file(recording_, std::ios::binary);
    if (!file) {
        return std::unexpected(application::TunerError::gone);
    }
    Tables tables;
    ts::TSPacket packet;
    for (std::size_t read = 0; read < most_packets && !tables.complete(); ++read) {
        file.read(reinterpret_cast<char*>(packet.b), ts::PKT_SIZE);
        if (file.gcount() != static_cast<std::streamsize>(ts::PKT_SIZE)) {
            break;
        }
        if (packet.hasValidSync()) {
            tables.feed(packet);
        }
    }
    auto services = tables.services();
    if (!services) {
        return std::unexpected(application::TunerError::no_signal);
    }
    return std::move(*services);
}

std::expected<std::vector<application::ScannedService>, application::TunerError>
TsFileTuner::services(std::span<const std::uint8_t> packets)
{
    Tables tables;
    ts::TSPacket packet;
    for (std::size_t at = 0; at < std::min(most_packets, packets.size() / ts::PKT_SIZE) && !tables.complete(); ++at) {
        std::copy_n(packets.data() + at * ts::PKT_SIZE, ts::PKT_SIZE, packet.b);
        if (packet.hasValidSync()) {
            tables.feed(packet);
        }
    }
    auto services = tables.services();
    if (!services) {
        return std::unexpected(application::TunerError::no_signal);
    }
    return std::move(*services);
}

} // namespace qvn::adapters
