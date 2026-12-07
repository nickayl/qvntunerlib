#pragma once

#include <bitset>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

#include "domain/multiplex.hpp"

namespace qvn::delivery {

/// @brief The bounded set of transport-packet identifiers requested by a client.
class SatIpPids final {
public:
    /// @brief Reads all, none or a list of at most 32 distinct MPEG-TS packet identifiers.
    [[nodiscard]] static std::optional<SatIpPids> read(std::string_view text);
    /// @brief Determines whether the packet belongs to the set.
    [[nodiscard]] bool keeps(std::span<const std::uint8_t, 188> packet) const noexcept;
private:
    std::bitset<8192> selected_;
};

/// @brief One supported SAT>IP tuning request.
struct SatIpTuning {
    std::unique_ptr<domain::Multiplex> multiplex;
    SatIpPids pids;
    /// @brief Reads the DVB-T, DVB-T2 or DVB-C tuning subset; unsupported or malformed fields are refused.
    [[nodiscard]] static std::optional<SatIpTuning> read(std::string_view query);
};

} // namespace qvn::delivery
