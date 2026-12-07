#include "signalled_table.hpp"

#include <tsEIT.h>
#include <tsNIT.h>
#include <tsPAT.h>
#include <tsSDT.h>
#include <tsShortEventDescriptor.h>

#include <format>
#include <ranges>

namespace qvn::probe {
namespace {

/// The program association table.
class PatTable final : public SignalledTable {
public:
    std::string_view name() const noexcept override { return "PAT"; }
    ts::PID pid() const noexcept override { return ts::PID_PAT; }
    Delivery delivery() const noexcept override { return Delivery::whole_table; }
    bool carries(ts::TID tid) const noexcept override { return tid == ts::TID_PAT; }

    std::optional<std::string> describe(ts::DuckContext& duck, const ts::BinaryTable& table) const override
    {
        const ts::PAT pat(duck, table);
        if (!pat.isValid()) {
            return std::nullopt;
        }
        std::string summary = std::format("transport stream {}, {} service(s)", pat.ts_id, pat.pmts.size());
        for (const auto& [service, pmt] : pat.pmts) {
            summary += std::format(", service {} on PMT PID {}", service, pmt);
        }
        return summary;
    }
};

/// The network information table of the actual network.
class NitTable final : public SignalledTable {
public:
    std::string_view name() const noexcept override { return "NIT"; }
    ts::PID pid() const noexcept override { return ts::PID_NIT; }
    Delivery delivery() const noexcept override { return Delivery::whole_table; }
    bool carries(ts::TID tid) const noexcept override { return tid == ts::TID_NIT_ACT; }

    std::optional<std::string> describe(ts::DuckContext& duck, const ts::BinaryTable& table) const override
    {
        const ts::NIT nit(duck, table);
        if (!nit.isValid()) {
            return std::nullopt;
        }
        return std::format("network {}, {} transport stream(s)", nit.network_id, nit.transports.size());
    }
};

/// The service description table of the actual transport stream.
class SdtTable final : public SignalledTable {
public:
    std::string_view name() const noexcept override { return "SDT"; }
    ts::PID pid() const noexcept override { return ts::PID_SDT; }
    Delivery delivery() const noexcept override { return Delivery::whole_table; }
    bool carries(ts::TID tid) const noexcept override { return tid == ts::TID_SDT_ACT; }

    std::optional<std::string> describe(ts::DuckContext& duck, const ts::BinaryTable& table) const override
    {
        const ts::SDT sdt(duck, table);
        if (!sdt.isValid()) {
            return std::nullopt;
        }
        std::string summary = std::format("transport stream {}", sdt.ts_id);
        for (const auto& [id, service] : sdt.services) {
            summary += std::format(", service {} '{}' by '{}'", id, service.serviceName(duck).toUTF8(), service.providerName(duck).toUTF8());
        }
        return summary;
    }
};

/// The event information tables, present/following and schedule, of any transport stream.
class EitTable final : public SignalledTable {
public:
    std::string_view name() const noexcept override { return "EIT"; }
    ts::PID pid() const noexcept override { return ts::PID_EIT; }
    // EIT schedule leaves section numbers unused, so a whole table never completes.
    Delivery delivery() const noexcept override { return Delivery::every_section; }
    bool carries(ts::TID tid) const noexcept override { return tid >= ts::TID_EIT_MIN && tid <= ts::TID_EIT_MAX; }

    std::optional<std::string> describe(ts::DuckContext& duck, const ts::BinaryTable& table) const override
    {
        const ts::EIT eit(duck, table);
        if (!eit.isValid()) {
            return std::nullopt;
        }
        std::string summary = std::format("table 0x{:02X}, service {} of transport stream {} on network {}, {} event(s)", int(eit.tableId()), eit.service_id, eit.ts_id, eit.onetw_id, eit.events.size());
        for (const auto& event : eit.events | std::views::values) {
            ts::ShortEventDescriptor text;
            const bool named = event.descs.search(duck, ts::DID_DVB_SHORT_EVENT, text) < event.descs.count() && text.isValid();
            summary += std::format(", event {} '{}' for {} s", event.event_id, named ? text.event_name.toUTF8() : std::string(), event.duration.count());
        }
        return summary;
    }
};

}  // namespace

std::vector<std::unique_ptr<const SignalledTable>> signalled_tables()
{
    std::vector<std::unique_ptr<const SignalledTable>> kinds;
    kinds.push_back(std::make_unique<PatTable>());
    kinds.push_back(std::make_unique<NitTable>());
    kinds.push_back(std::make_unique<SdtTable>());
    kinds.push_back(std::make_unique<EitTable>());
    return kinds;
}

}  // namespace qvn::probe
