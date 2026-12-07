#pragma once

#include <bitset>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "domain/multiplex.hpp"

namespace qvn::delivery {

/// @brief The bounded set of transport-packet identifiers requested by a client.
class SatIpPids final {
public:
    /// @brief Reads all, none or a list of at most 32 distinct MPEG-TS packet identifiers.
    /// @param text The validated wire request.
    /// @return The selection, or none for invalid input.
    [[nodiscard]] static std::optional<SatIpPids> read(std::string_view text);
    /// @brief Determines whether the packet belongs to the set.
    /// @param packet One complete transport packet.
    /// @return True when its identifier is selected.
    [[nodiscard]] bool keeps(std::span<const std::uint8_t, 188> packet) const noexcept;
private:
    std::bitset<8192> selected_;
};

/// @brief The delivery-specific RTCP announcement fields in wire order.
struct SatIpReceptionParameters {
    /// @brief The SAT>IP announcement version for the delivery.
    std::string version;
    /// @brief The comma-separated carrier parameters following the quality.
    std::string fields;
    /// @brief The validated PID selection.
    std::string pids;
};

/// @brief One supported SAT>IP tuning request.
struct SatIpTuning {
    /// @brief The requested carrier.
    std::unique_ptr<domain::Multiplex> multiplex;
    /// @brief The requested PID filter.
    SatIpPids pids;
    /// @brief The corresponding SES1 report parameters.
    SatIpReceptionParameters report;
    /// @brief Reads the DVB-T, DVB-T2 or DVB-C tuning subset; unsupported or malformed fields are refused.
    [[nodiscard]] static std::optional<SatIpTuning> read(std::string_view query);
};

} // namespace qvn::delivery
