/// @file
/// The kinds of signalled table the probe reads.

#pragma once

#include <tsBinaryTable.h>
#include <tsDuckContext.h>
#include <tsTS.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace qvn::probe {

/// How a kind of table is taken from the demultiplexer.
enum class Delivery {
    /// Once every section of the table has arrived.
    whole_table,
    /// Section by section, for tables whose section numbering has gaps by design.
    every_section,
};

/// One kind of signalled table.
class SignalledTable {
public:
    SignalledTable() = default;
    SignalledTable(const SignalledTable&) = delete;
    SignalledTable& operator=(const SignalledTable&) = delete;
    virtual ~SignalledTable() = default;

    /// @return The acronym of the table.
    [[nodiscard]] virtual std::string_view name() const noexcept = 0;

    /// @return The PID that carries the table.
    [[nodiscard]] virtual ts::PID pid() const noexcept = 0;

    /// @return The way the table is taken from the demultiplexer.
    [[nodiscard]] virtual Delivery delivery() const noexcept = 0;

    /// @param tid A table identifier met on pid().
    /// @return True when this kind decodes that identifier.
    [[nodiscard]] virtual bool carries(ts::TID tid) const noexcept = 0;

    /// Decodes a table of this kind.
    /// @param duck The TSDuck context the table is decoded in.
    /// @param table A valid table whose identifier carries() accepts.
    /// @return A one line summary, or nothing when the content does not decode.
    [[nodiscard]] virtual std::optional<std::string> describe(ts::DuckContext& duck, const ts::BinaryTable& table) const = 0;
};

/// The kinds the probe looks for: PAT, NIT, SDT and EIT.
/// @return One instance of each kind, in PID order.
[[nodiscard]] std::vector<std::unique_ptr<const SignalledTable>> signalled_tables();

}  // namespace qvn::probe
