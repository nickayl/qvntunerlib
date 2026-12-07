#include "adapters/tsduck/tsduck_service_filter.hpp"

#include <set>

#include "tsBinaryTable.h"
#include "tsDuckContext.h"
#include "tsOneShotPacketizer.h"
#include "tsPAT.h"
#include "tsPMT.h"
#include "tsSectionDemux.h"
#include "tsTSPacket.h"
#include "tsTableHandlerInterface.h"

namespace qvn::adapters {

class TsduckServiceFilter::Tables final : private ts::TableHandlerInterface {
public:
    explicit Tables(domain::ServiceId service) : service_(service.value()), demux_(duck_, this)
    {
        demux_.addPID(ts::PID_PAT);
    }

    void filter(std::span<const std::uint8_t> packets, std::vector<std::uint8_t>& kept)
    {
        for (std::size_t at = 0; at + ts::PKT_SIZE <= packets.size(); at += ts::PKT_SIZE) {
            ts::TSPacket packet;
            std::copy_n(packets.begin() + static_cast<std::ptrdiff_t>(at), ts::PKT_SIZE, packet.b);
            if (!packet.hasValidSync()) {
                continue;
            }

            demux_.feedPacket(packet);
            const ts::PID pid = packet.getPID();
            if (pid == ts::PID_PAT) {
                // One programme table of ours goes out where one of the multiplex started.
                if (packet.getPUSI()) {
                    for (ts::TSPacket own : programmes_) {
                        own.setCC(continuity_++ & 0x0F);
                        kept.insert(kept.end(), own.b, own.b + ts::PKT_SIZE);
                    }
                }
            } else if (!programmes_.empty() && (pid == map_pid_ || streams_.contains(pid))) {
                kept.insert(kept.end(), packet.b, packet.b + ts::PKT_SIZE);
            }
        }
    }

    [[nodiscard]] bool found() const noexcept { return !programmes_.empty(); }

private:
    void handleTable(ts::SectionDemux&, const ts::BinaryTable& table) override
    {
        if (table.tableId() == ts::TID_PAT) {
            read_programmes(ts::PAT(duck_, table));
        } else if (table.tableId() == ts::TID_PMT) {
            read_map(ts::PMT(duck_, table));
        }
    }

    void read_programmes(const ts::PAT& all)
    {
        if (!all.isValid()) {
            return;
        }
        const auto listed = all.pmts.find(service_);
        if (listed == all.pmts.end()) {
            // The service left the multiplex: nothing of it passes any more.
            forget_map();
            programmes_.clear();
            return;
        }
        if (listed->second != map_pid_) {
            forget_map();
            map_pid_ = listed->second;
            demux_.addPID(map_pid_);
        }

        ts::PAT own(all.version(), all.isCurrent(), all.ts_id, ts::PID_NULL);
        own.pmts[service_] = map_pid_;
        ts::OneShotPacketizer packetizer(duck_, ts::PID_PAT);
        packetizer.addTable(duck_, own);
        packetizer.getPackets(programmes_);
    }

    void read_map(const ts::PMT& map)
    {
        if (!map.isValid() || map.service_id != service_) {
            return;
        }
        streams_.clear();
        for (const auto& [pid, stream] : map.streams) {
            streams_.insert(pid);
        }
        if (map.pcr_pid != ts::PID_NULL) {
            streams_.insert(map.pcr_pid);
        }
    }

    void forget_map()
    {
        if (map_pid_ != ts::PID_NULL) {
            demux_.removePID(map_pid_);
        }
        map_pid_ = ts::PID_NULL;
        streams_.clear();
    }

    std::uint16_t service_;
    ts::DuckContext duck_;
    ts::SectionDemux demux_;
    ts::TSPacketVector programmes_;
    ts::PID map_pid_ = ts::PID_NULL;
    std::set<ts::PID> streams_;
    std::uint8_t continuity_ = 0;
};

TsduckServiceFilter::TsduckServiceFilter(domain::ServiceId service) : tables_(std::make_unique<Tables>(service)) {}

TsduckServiceFilter::~TsduckServiceFilter() = default;

void TsduckServiceFilter::filter(std::span<const std::uint8_t> packets, std::vector<std::uint8_t>& kept)
{
    tables_->filter(packets, kept);
}

bool TsduckServiceFilter::found() const noexcept
{
    return tables_->found();
}

} // namespace qvn::adapters