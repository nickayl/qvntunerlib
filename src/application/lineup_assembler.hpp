#pragma once

#include <memory>
#include <span>
#include <vector>

#include "application/lineup.hpp"
#include "application/scan_use_case.hpp"

namespace qvn::application {

/// @brief Turns what a scan found into the channels of a line-up.
class LineupAssembler final {
public:
    /// @brief Pairs each service of a report with the carrier it was read from.
    /// @param report The report of a scan.
    /// @param carriers The carriers that scan was asked.
    /// @return The channels, in the order of the report; a service whose multiplex is none of the carriers is left out.
    [[nodiscard]] std::vector<Channel> assemble(const ScanReport& report,
        std::span<const std::shared_ptr<const domain::Multiplex>> carriers) const;
};

} // namespace qvn::application